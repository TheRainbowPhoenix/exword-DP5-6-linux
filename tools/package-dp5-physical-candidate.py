#!/usr/bin/env python3
"""Generate regional metadata for a guarded, non-bootable candidate.
Do not install or upload to a real device until reviewed.
"""
import argparse
from pathlib import Path
import shutil
ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument("profile", choices=["d6600", "a8500"])
ap.add_argument("loader", type=Path)
ap.add_argument("out", type=Path)
a=ap.parse_args()
appid, title, region = ("D66LX", "D6600 Linux candidate", "cn") if a.profile=="d6600" else ("A85LX", "A8500 Linux candidate", "ja")
assert a.loader.read_bytes().startswith(b"CASIODICPLUGIN10dp5ld\0")
d=a.out/appid
d.mkdir(parents=True, exist_ok=True)
files={
"diction.htm": ['<html>','<head>',f'<title>{title}</title>','<meta name="soft" content="OFF">','</head>','<body>','</body>','</html>'],
("infdpcn3.htm" if region=="cn" else "infodp5.htm"): ['dicapl="700"',f'id="{appid}"','history="OFF"','kjump="OFF"','','#switch;'],
("infgtcn3.htm" if region=="cn" else "infogt5.htm"): ['more_srch="OFF"','narrow_srch="OFF"','order_srch="OFF"','center="OFF"','tts_lang="of"','addin="ON,dp5ld.d01"','jp_lang="of"','pic_prev="OFF"','list_idec="OFF"'],
}
for name,lines in files.items():
    (d/name).write_bytes(("\r\n".join(lines)+"\r\n").encode("ascii"))
shutil.copyfile(a.loader, d/"dp5ld.d01")
(d/"fileinfo.cji").write_bytes(b"")
(a.out/"NOT-BOOTABLE.txt").write_text("Guarded hardware candidate: not a bootable or approved installation package.\n")
