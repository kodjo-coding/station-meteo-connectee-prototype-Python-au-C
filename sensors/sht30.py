"""
Capteur Sensirion SHT30 (temperature + humidite relative) sur bus I2C.

Cablage :
  - VCC    : 3.3 V (le SHT30 accepte 2.4 - 5.5 V mais le Pi est 3.3 V)
  - GND    : Black
  - SCL    : Yellow -> GPIO 3 / I2C1 SCL (pin 5)
  - SDA    : Green/Blue -> GPIO 2 / I2C1 SDA (pin 3)
Adresse :
  - 0x44 (ADDR pin a la masse), 0x45 si tire au VDD.

Protocole simplifie utilise ici :
  - Single-shot, repeatabilite haute, sans clock-stretching : 0x24 0x00
  - Attendre ~15 ms (typ.) avant lecture
  - Lire 6 octets : T_msb, T_lsb, T_crc, H_msb, H_lsb, H_crc
  - Conversion :
        T(C) = -45 + 175 * T_raw / 65535
        RH(%) = 100 * H_raw / 65535
  - CRC-8 polynome 0x31, init 0xFF
"""

import time
import threading
import logging

from smbus2 import SMBus, i2c_msg

from config import I2C_BUS, SHT30_ADDR, SHT30_PERIOD_S

log = logging.getLogger(__name__)


def _crc8(data: bytes) -> int:
    """CRC-8 / polynome 0x31 / init 0xFF (Sensirion)."""
    crc = 0xFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            if crc & 0x80:
                crc = ((crc << 1) ^ 0x31) & 0xFF
            else:
                crc = (crc << 1) & 0xFF
    return crc


class SHT30:
    """Lecture periodique du SHT30 dans un thread dedie."""

    # Single-shot, high-repeatability, no clock-stretching
    CMD_MEASURE = (0x24, 0x00)

    def __init__(self, bus_num=I2C_BUS, address=SHT30_ADDR,
                 period_s=SHT30_PERIOD_S):
        self._bus_num  = bus_num
        self._addr     = address
        self._period   = period_s

        self._bus = SMBus(bus_num)
        self._lock   = threading.Lock()
        self._stop   = threading.Event()
        self._thread = None

        self._data = {"temperature_c": None, "humidity_pct": None}

    # ------------------------------------------------------------------
    def _read_once(self):
        """Une mesure : envoi commande, attente, lecture 6 octets."""
        # Envoi : write_i2c_block_data(addr, register=cmd_msb, [cmd_lsb])
        self._bus.write_i2c_block_data(self._addr,
                                       self.CMD_MEASURE[0],
                                       [self.CMD_MEASURE[1]])
        # Datasheet : Tmax = 15 ms en haute repeatabilite
        time.sleep(0.020)

        msg = i2c_msg.read(self._addr, 6)
        self._bus.i2c_rdwr(msg)
        data = bytes(msg)

        # Verification CRC (rejet si erronee)
        if _crc8(data[0:2]) != data[2]:
            raise IOError("SHT30: CRC temperature invalide")
        if _crc8(data[3:5]) != data[5]:
            raise IOError("SHT30: CRC humidite invalide")

        t_raw = (data[0] << 8) | data[1]
        h_raw = (data[3] << 8) | data[4]
        temp_c = -45.0 + 175.0 * (t_raw / 65535.0)
        rh     = 100.0 * (h_raw / 65535.0)
        return temp_c, max(0.0, min(100.0, rh))

    # ------------------------------------------------------------------
    def start(self):
        self._thread = threading.Thread(target=self._loop,
                                        name="SHT30Reader", daemon=True)
        self._thread.start()
        log.info("SHT30 demarre (bus=%d, addr=0x%02x, periode=%.1fs)",
                 self._bus_num, self._addr, self._period)

    def stop(self):
        self._stop.set()
        if self._thread:
            self._thread.join(timeout=2)
        try:
            self._bus.close()
        except Exception:
            pass

    def _loop(self):
        while not self._stop.is_set():
            try:
                t, h = self._read_once()
                with self._lock:
                    self._data["temperature_c"] = round(t, 2)
                    self._data["humidity_pct"]  = round(h, 1)
            except Exception as e:
                log.warning("SHT30 lecture echouee : %s", e)
            self._stop.wait(self._period)

    # ------------------------------------------------------------------
    def get_data(self):
        with self._lock:
            return dict(self._data)
