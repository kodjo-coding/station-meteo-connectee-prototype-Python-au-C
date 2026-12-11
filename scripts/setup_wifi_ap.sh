#!/bin/bash
# =============================================================================
# Configure le Raspberry Pi 3 B+ en point d'acces Wi-Fi pour la station meteo.
# A executer une seule fois en root :  sudo ./setup_wifi_ap.sh
#
# SSID    : meteo-station
# Mot de passe : meteo1234   (changer dans le fichier hostapd.conf)
# IP du Pi sur wlan0 : 192.168.4.1
# La station web sera alors accessible sur http://192.168.4.1:8080
# =============================================================================

set -e

if [ "$EUID" -ne 0 ]; then
  echo "Doit etre execute en root (sudo)."
  exit 1
fi

apt-get update
apt-get install -y hostapd dnsmasq

systemctl unmask hostapd
systemctl stop  hostapd dnsmasq

# --- IP statique sur wlan0 ---------------------------------------------------
cat >> /etc/dhcpcd.conf <<'EOF'

# Station meteo - point d'acces
interface wlan0
    static ip_address=192.168.4.1/24
    nohook wpa_supplicant
EOF

# --- DHCP / DNS (dnsmasq) ----------------------------------------------------
mv /etc/dnsmasq.conf /etc/dnsmasq.conf.orig 2>/dev/null || true
cat > /etc/dnsmasq.conf <<'EOF'
interface=wlan0
dhcp-range=192.168.4.10,192.168.4.50,255.255.255.0,24h
domain=local
address=/meteo.local/192.168.4.1
EOF

# --- hostapd -----------------------------------------------------------------
cat > /etc/hostapd/hostapd.conf <<'EOF'
interface=wlan0
driver=nl80211
ssid=meteo-station
hw_mode=g
channel=7
wmm_enabled=0
macaddr_acl=0
auth_algs=1
ignore_broadcast_ssid=0
wpa=2
wpa_passphrase=meteo1234
wpa_key_mgmt=WPA-PSK
wpa_pairwise=TKIP
rsn_pairwise=CCMP
EOF

sed -i 's|#DAEMON_CONF=""|DAEMON_CONF="/etc/hostapd/hostapd.conf"|' /etc/default/hostapd

systemctl enable hostapd
systemctl enable dnsmasq

echo
echo "Installation terminee. Redemarrer le Pi :  sudo reboot"
echo "Le Wi-Fi 'meteo-station' apparaitra apres le boot."
