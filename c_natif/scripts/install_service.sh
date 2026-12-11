#!/bin/bash
# =============================================================================
# Installe la station meteo (binaire C) en service systemd.
# Usage : sudo ./install_service.sh
#
# Suppose que 'make install' a ete fait (binaire en /usr/local/bin
# et pages web en /usr/local/share/weather-station/web/).
# =============================================================================
set -e
[ "$EUID" -eq 0 ] || { echo "Doit etre execute en root."; exit 1; }

mkdir -p /var/lib/weather

cat > /etc/systemd/system/weather-station.service <<'EOF'
[Unit]
Description=Station meteo Raspberry Pi (C)
After=network.target

[Service]
Type=simple
User=root
WorkingDirectory=/usr/local/share/weather-station
ExecStart=/usr/local/bin/weather_station
Restart=on-failure
RestartSec=5
StandardOutput=journal
StandardError=journal

[Install]
WantedBy=multi-user.target
EOF

systemctl daemon-reload
systemctl enable weather-station.service
systemctl restart weather-station.service
echo "Service lance ; statut :"
systemctl --no-pager status weather-station.service || true
