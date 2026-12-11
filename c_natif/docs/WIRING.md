# Schemas de cablage des 4 capteurs

Le materiel est strictement identique a la version Python ; seules les
bibliotheques d'acces changent. Numerotation **BCM** (numero du GPIO) +
numero physique de la pin sur le connecteur 40 broches du Pi 3 B+.

## Pinout Raspberry Pi (broches utilisees)

```
                        +3.3V  [1]   [2]  +5V
                  GPIO2/SDA   [3]   [4]  +5V          <- I2C SDA (SHT30)
                  GPIO3/SCL   [5]   [6]  GND          <- I2C SCL (SHT30)
                      GPIO4   [7]   [8]  GPIO14/TXD   <- (UART non utilise)
                        GND   [9]  [10]  GPIO15/RXD   <- UART RX (CAM-M8)
                     GPIO17  [11]  [12]  GPIO18       <- Vitesse vent
                     GPIO27  [13]  [14]  GND          <- Direction vent
                     GPIO22  [15]  [16]  GPIO23       <- Pluviometre
```

---

## 1. Anemometre + girouette ULTIMETER Pro

```
   ULTIMETER Pro                                Raspberry Pi 3 B+
   +---------------+
   |   Vitesse     |  Noir  ----------------------+ GND      (pin 6)
   |   (paire 1)   |  Jaune ----------------------+ GPIO 17  (pin 11)
   |               |                                 (pull-up via libgpiod)
   |   Direction   |  Rouge ----------------------+ GND      (pin 14)
   |   (paire 2)   |  Vert  ----------------------+ GPIO 27  (pin 13)
   +---------------+                                 (pull-up via libgpiod)
```

Activation logicielle des pull-ups : la bibliotheque `libgpiod` configure
elle-meme les pull-ups via le drapeau `GPIOD_LINE_REQUEST_FLAG_BIAS_PULL_UP`
(necessite libgpiod >= 1.5, installe par defaut sur Bullseye/Bookworm).

---

## 2. Module GNSS u-blox CAM-M8

```
    CAM-M8 (broches utiles)              Raspberry Pi 3 B+
    +----------------+
    |  VCC      (9)  | <----- 3.3 V ----+  pin 1
    |  GND     (10)  | <----- GND ------+  pin 6
    |  TXD     (25)  | -----> RX -------+  pin 10  (GPIO15)
    |  RXD     (26)  | <----- TX -------+  pin 8   (GPIO14, optionnel)
    +----------------+

  Activation UART :
    sudo raspi-config -> Interface Options -> Serial Port
       Login shell over serial?     -> NO
       Serial port hardware enabled? -> YES
    /dev/serial0 doit alors exister (alias).
```

---

## 3. SHT30 (T + RH) sur I2C

```
    SHT30 (cable 4 fils)                 Raspberry Pi 3 B+
    +-------------+
    | VCC (rouge) | <----- 3.3 V ----+  pin 1
    | GND (noir)  | <----- GND ------+  pin 6
    | SDA (vert/  | <-+--- SDA ------+  pin 3   (GPIO2/SDA1)
    |     bleu)   |   |
    | SCL (jaune) | <-+--- SCL ------+  pin 5   (GPIO3/SCL1)
    +-------------+

  Activation I2C :
    sudo raspi-config -> Interface Options -> I2C -> Enable
    sudo apt install -y i2c-tools
    sudo i2cdetect -y 1     # le 0x44 doit apparaitre
```

La plupart des breakouts SHT30 du marche integrent les pull-ups I2C
(typiquement 10 kohm) ; sinon ajouter 2 resistances de 4.7 kohm vers +3.3V.

---

## 4. Pluviometre PRONAMIC PCB 9602

```
    PRONAMIC PCB 9602                    Raspberry Pi 3 B+
    +-----------------+
    | Borne 1 (NC) |--+ non utilise
    | Borne 2 (NC) |--+ non utilise
    | Borne 3 (NO) |---------- GND ------+ pin 9
    | Borne 4 (NO) |---------- signal ---+ GPIO 22 (pin 15)
    +-----------------+                    (pull-up via libgpiod)

  Le PCB integre deja une resistance de 1 kohm en serie + une diode TVS
  en parallele pour la protection ESD.
```

Detection : front DESCENDANT (au repos la pull-up tient la ligne a HIGH ;
le basculement de l'auget ferme le reed et tire la ligne au GND).
Filtrage : `bouncetime` 200 ms (cf. datasheet) + filtre logiciel
complementaire dans le thread.

---

## Diagramme global des connexions

```
                      +-------------------------+
                      |  Raspberry Pi 3 B+      |
                      |                         |
   ULTIMETER Pro ----+|  Pin 11 (GPIO17) <------+--- Vitesse  (Jaune)
       Vitesse        |  Pin 6  (GND)    <------+--- Vitesse  (Noir)
       Direction -----+  Pin 13 (GPIO27) <------+--- Direction (Vert)
                      |  Pin 14 (GND)    <------+--- Direction (Rouge)
                      |                         |
   CAM-M8 GNSS  ------+  Pin 1  (3.3V)   ------>+--- VCC
                      |  Pin 6  (GND)    ------>+--- GND
                      |  Pin 10 (RX)     <------+--- TXD
                      |                         |
   SHT30        ------+  Pin 1  (3.3V)   ------>+--- VCC
                      |  Pin 6  (GND)    ------>+--- GND
                      |  Pin 3  (SDA)    <----->+--- SDA
                      |  Pin 5  (SCL)    <----->+--- SCL
                      |                         |
   PRONAMIC 9602 ----+|  Pin 15 (GPIO22) <------+--- Borne 4 (NO)
                      |  Pin 9  (GND)    <------+--- Borne 3 (NO)
                      +-------------------------+
```
