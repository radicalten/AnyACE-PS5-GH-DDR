#!/usr/bin/env python3
# AnyACE-PS5-GH-DDR
# Copyright (C) 2026 radicalten
# New code for this edition; upstream and third-party credits are
# retained in README.md and in the existing file comments.
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
"""Embed a PNG icon as a C byte array using only the Python standard library."""

from pathlib import Path
import sys


def main(argv):
    if len(argv) != 3:
        print("usage: gen_icon_data.py <icon.png> <icon_data.c>", file=sys.stderr)
        return 2
    data = Path(argv[1]).read_bytes()
    out = ["/* Generated from assets/icon0.png by make for AnyACE-PS5-GH-DDR. */",
           "const unsigned char icon_png_data[] = {"]
    for i in range(0, len(data), 12):
        chunk = data[i:i + 12]
        comma = "," if i + 12 < len(data) else ""
        out.append("  " + ", ".join("0x%02x" % b for b in chunk) + comma)
    out.append("};")
    out.append("const unsigned int icon_png_data_len = sizeof icon_png_data;")
    Path(argv[2]).write_text("\n".join(out) + "\n", encoding="utf-8")
    print("%s: %d bytes of icon embedded" % (argv[2], len(data)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
