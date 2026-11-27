#!/bin/bash
# Run on the droplet as root (or via sudo): installs or updates the tone server behind Caddy.
# Expects /tmp/guitarrero-deploy/ to hold the binary, the unit and the Caddyfile.
set -euo pipefail
src=/tmp/guitarrero-deploy
export DEBIAN_FRONTEND=noninteractive

if ! command -v caddy >/dev/null || ! command -v fail2ban-client >/dev/null; then
	apt-get update -q
	apt-get install -yq caddy fail2ban unattended-upgrades
fi

id guitarrero >/dev/null 2>&1 || useradd --system --home-dir /nonexistent --shell /usr/sbin/nologin guitarrero
install -d -o guitarrero -g guitarrero -m 750 /mnt/guitarrero_library/library

install -m 755 "$src/guitarrero-server" /usr/local/bin/guitarrero-server
install -m 644 "$src/guitarrero-server.service" /etc/systemd/system/guitarrero-server.service
install -m 644 "$src/Caddyfile" /etc/caddy/Caddyfile

systemctl daemon-reload
systemctl enable --now fail2ban
systemctl enable guitarrero-server
systemctl restart guitarrero-server
systemctl reload-or-restart caddy
systemctl --no-pager --lines=5 status guitarrero-server
