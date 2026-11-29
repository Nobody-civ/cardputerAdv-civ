#!/bin/sh
# Developer install on a CardputerZero (no store needed). Run from the project folder:  sh packaging/install-dev.sh
# Builds, installs the launcher entry, grants Bluetooth capabilities. Needs sudo. Undo: sh packaging/uninstall-dev.sh
set -e
cd "$(dirname "$0")/.."
make build/civ-zero
sudo install -m 0755 build/civ-zero /usr/share/APPLaunch/bin/civ-zero
sudo install -m 0644 packaging/icon.png /usr/share/APPLaunch/share/images/civ-zero.png
sudo install -m 0644 packaging/civ-zero.desktop /usr/share/APPLaunch/applications/civ-zero.desktop
sudo sh packaging/postinst
echo "Installed. Restart the launcher (or reboot) if 'Civ Zero' does not appear in the app list."
