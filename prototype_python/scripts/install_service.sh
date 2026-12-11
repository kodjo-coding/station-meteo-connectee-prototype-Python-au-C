#!/bin/bash
# =============================================================================
# Installe la station meteo en service systemd (demarrage automatique).
# Usage :  sudo ./install_service.sh /chemin/absolu/vers/weather_station
# =============================================================================
set -e

if [ "$EUID" -ne 0 ]; then echo "Doit etre execute en root."; exit 1; fi
APP_DIR="${1:-/home/pi/weather_station}"

mkdir -p /var/lib/weather
chown pi:pi /var/lib/weather

cat > /etc/systemd/system/weather-station.service <<EOF
[Unit]
Description=Station meteo Raspberry Pi
After=network.target

[Service]
Type=simple
User=root
WorkingDirectory=${APP_DIR}
ExecStart=/usr/bin/python3 ${APP_DIR}/main.py
Restart=on-failure
RestartSec=5

[Install]
WantedBy=multi-user.target
EOF

systemctl daemon-reload
systemctl enable weather-station.service
systemctl start  weather-station.service
echo "Service lance ; statut :"
systemctl --no-pager status weather-station.service || true
