#!/bin/sh
set -e
if [ "$(id -u)" -ne 0 ]; then
    exec sudo "$0" "$@"
fi

install -m 755 pfx /usr/local/bin/pfx
echo "[+] pfx installed"
