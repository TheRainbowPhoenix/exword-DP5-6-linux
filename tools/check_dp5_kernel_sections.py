#!/usr/bin/env python3
"""Check SH boot ABI / vectors and report resident kernel size, not zImage size."""
import argparse
import json
from pathlib import Path


def report(symbols, gc, swap):
    assert symbols["_text"] == symbols["empty_zero_page"], "zero page moved"
    assert symbols["_stext"] - symbols["_text"] == 4096, "SH entry offset changed"
    assert symbols["vbr_base"] % 4096 == 0, "VBR alignment changed"
    assert symbols["handle_interrupt"] - symbols["vbr_base"] == 0x600, "IRQ vector moved"
    assert symbols["__machvec_end"] > symbols["__machvec_start"], "missing machine vector"
    assert symbols["__machvec_start"] <= symbols["mv_dp5"] < symbols["__machvec_end"], "missing DP5 machine vector"
    resident = (symbols["__init_begin"] - symbols["_text"] +
                symbols["_end"] - symbols["__init_end"])
    return {"linker_gc": bool(gc), "swap_built": bool(swap),
            "text_bytes": symbols["_etext"] - symbols["_stext"],
            "resident_image_bytes": resident,
            "init_bytes": symbols["__init_end"] - symbols["__init_begin"],
            "expanded_image_bytes": symbols["_end"] - symbols["_text"]}


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("system_map", type=Path)
    p.add_argument("--gc", type=int, choices=(0, 1), required=True)
    p.add_argument("--swap", type=int, choices=(0, 1), required=True)
    a = p.parse_args()
    symbols = {v[2]: int(v[0], 16) for line in a.system_map.read_text().splitlines()
               if len(v := line.split()) == 3}
    print(json.dumps(report(symbols, a.gc, a.swap), indent=2))
