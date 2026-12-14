#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Check internal Flash/SRAM budget against Output/atk_f407.map.

Usage:
    python tools/check_memory_budget.py [map file]

Exit code 0 = within budget, 1 = budget exceeded or map not found.
"""

import os
import re
import sys

# ---- hard budget (Top16 #15) ------------------------------------------------
ROM_LIMIT_B = 300 * 1024      # 1 MB Flash, keep 700 KB for future work
IRAM_LIMIT_B = 127 * 1024     # 128 KB SRAM, keep 1 KB for main stack reserve

RE_ER_IROM1 = re.compile(
    r"Execution Region ER_IROM1 \(Exec base: 0x[0-9A-Fa-f]+, Load base: 0x[0-9A-Fa-f]+, "
    r"Size: 0x([0-9A-Fa-f]+)")
RE_ER_IRAM1 = re.compile(
    r"Execution Region RW_IRAM1 \(Exec base: 0x[0-9A-Fa-f]+, Load base: 0x[0-9A-Fa-f]+, "
    r"Size: 0x([0-9A-Fa-f]+)")


def default_map_path():
    here = os.path.dirname(os.path.abspath(__file__))
    return os.path.join(os.path.dirname(here), "Output", "atk_f407.map")


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else default_map_path()
    if not os.path.isfile(path):
        print("[mem] map not found: %s" % path)
        return 1

    with open(path, "r", encoding="utf-8", errors="ignore") as f:
        text = f.read()

    rom = RE_ER_IROM1.search(text)
    iram = RE_ER_IRAM1.search(text)
    if not rom or not iram:
        print("[mem] cannot parse ER_IROM1 / RW_IRAM1 from map")
        return 1

    rom_b = int(rom.group(1), 16)
    iram_b = int(iram.group(1), 16)

    print("[mem] map          : %s" % path)
    print("[mem] Flash (ER_IROM1) : %7d B (%6.2f KB, %5.2f%%) limit %d B"
          % (rom_b, rom_b / 1024.0, rom_b * 100.0 / (1024 * 1024), ROM_LIMIT_B))
    print("[mem] SRAM  (RW_IRAM1) : %7d B (%6.2f KB, %5.2f%%) limit %d B"
          % (iram_b, iram_b / 1024.0, iram_b * 100.0 / (128 * 1024), IRAM_LIMIT_B))
    print("[mem] Flash headroom   : %7d B" % (ROM_LIMIT_B - rom_b))
    print("[mem] SRAM  headroom   : %7d B" % (IRAM_LIMIT_B - iram_b))

    ok = True
    if rom_b > ROM_LIMIT_B:
        print("[mem] FAIL: Flash budget exceeded")
        ok = False
    if iram_b > IRAM_LIMIT_B:
        print("[mem] FAIL: internal SRAM budget exceeded")
        ok = False

    print("[mem] PASS" if ok else "[mem] FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
