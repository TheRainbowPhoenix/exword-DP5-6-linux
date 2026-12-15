#!/bin/sh
# CI-only test: deliberately seed a wrong date, then restore host UTC.
set -eu
bin=/apps/dp5x11/sntpd.bin
"$bin" --once 192.168.77.1:8123 >/data/sntp-seed.txt 2>&1
cat /data/sntp-seed.txt
sleep 3
"$bin" --once 192.168.77.1 >/data/sntp.txt 2>&1
cat /data/sntp.txt
sync
echo SNTP TEST COMPLETE
