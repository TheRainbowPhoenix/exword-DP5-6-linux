#!/bin/sh
# Real repeated HTTP through BusyBox. No JS or X11 connection needed.
# On the DP5 /data is the explicitly mounted writable SD partition.
url="${1:-http://192.168.77.1:8081/multi.txt}"
log="${2:-/data/netloop.txt}"
trap 'exit 0' HUP INT TERM
: > "$log" || exit 1
seq=0
while :; do
    seq=$((seq+1))
    if body=$(busybox wget -q -T 5 -O - "$url?seq=$seq"); then
        case "$body" in
            DP5-MULTI-*)
                printf '%s %s\n' "$seq" "$body" >> "$log" || exit 1
                sync
                printf 'HTTP %s %s\n' "$seq" "$body"
                ;;
            *) printf 'HTTP %s unexpected body\n' "$seq" ;;
        esac
    else
        printf 'HTTP %s failed\n' "$seq"
    fi
    sleep 1
done
