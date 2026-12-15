#!/usr/bin/env python3
"""Prove actual guest clock correction against captured host UDP timestamps."""
import json,re,sys
from pathlib import Path
seed, synced, log=map(Path,sys.argv[1:])
def epochs(path):
    text=path.read_text()
    assert "SNTP SYNC OK" in text,text
    return tuple(int(re.search(r'^'+tag+r' epoch (\d+)$',text,re.M)[1])
                 for tag in ("BEFORE","AFTER"))
s=epochs(seed)
a,b=epochs(synced)
events=[json.loads(line) for line in log.read_text().splitlines()]
hit=[e for e in events if e.get("event")=="reply" and e["port"]==123 and
     e["peer"]=="192.168.77.2" and e["source"]=="host-clock"]
assert len(hit)==1,events
assert abs(s[1]-946684800)<=2,s
assert 946684800<=a<946684860,(a,b)
assert abs(b-hit[0]["host_epoch"])<5,(b,hit)
assert b-a>86400,(a,b)
print(json.dumps({"seed_epoch":s[1],"guest_before":a,"guest_after":b,
                  "host_epoch":hit[0]["host_epoch"],
                  "absolute_error_seconds":abs(b-hit[0]["host_epoch"]),
                  "transport":"USB CDC Ethernet UDP","result":"PASS"},indent=2))
