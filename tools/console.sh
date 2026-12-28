#!/bin/sh
# Opens the C-HD console in tio and logs everything to references/<name>.txt
# (references/ is not in git). Quit with ctrl-t q.
#
#   tools/console.sh            logs to references/console.txt
#   tools/console.sh jd_test    logs to references/jd_test.txt
name="${1:-console}"
log="$(cd "$(dirname "$0")/.." && pwd)/references/$name.txt"
port=$(ls /dev/cu.usbmodem* 2>/dev/null | head -n 1)
[ -n "$port" ] || { echo "no /dev/cu.usbmodem* port: is the board connected?"; exit 1; }
mkdir -p "$(dirname "$log")"
echo "console on $port, log: $log"
exec tio --log --log-file "$log" "$port"
