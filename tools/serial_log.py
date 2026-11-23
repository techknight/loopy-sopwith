#!/usr/bin/env python3
#
# Copyright(C) 2026 Derek Quenneville
#
# You can redistribute and/or modify this program under the terms of the
# GNU General Public License version 2 as published by the Free Software
# Foundation, or any later version. This program is distributed WITHOUT
# ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
# FITNESS FOR A PARTICULAR PURPOSE.
#
"""Print what the cartridge wrote to a serial port, from LoopyMSE's log.

    python3 tools/serial_log.py LOG [PORT]

LOG is LoopyMSE's output under -v (scripts/capture.ps1 keeps it as
cap_out.txt beside the emulator), which logs every byte sent as
"[Serial] portN tx XX". PORT is 0 by default: the debug port, where an
AUTOPLAY=1 cartridge logs its run (platform/lp_autoplay.c), to compare with
`sopwithhost -l verify`. Port 1 is the MIDI stream to the synth. Standard
library only.
"""
import re
import sys


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    port = sys.argv[2] if len(sys.argv) == 3 else "0"
    pat = re.compile(r"\[Serial\] port%s tx ([0-9A-Fa-f]{2})\b" % re.escape(port))
    out = bytearray()
    with open(sys.argv[1], encoding="utf-8", errors="replace") as f:
        for line in f:
            m = pat.search(line)
            if m:
                out.append(int(m.group(1), 16))
    sys.stdout.write(out.decode("ascii", errors="replace"))


main()
