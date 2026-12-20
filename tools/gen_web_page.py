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

"""Embed web/index.html into src/web_page.c as a byte array.

Generation is unconditional when requested and fails loudly instead of leaving
an empty page behind after a successful-looking build recipe.
"""

from pathlib import Path
import sys


GENERATED_NOTICE = """/*
 * AnyACE-PS5-GH-DDR
 * AnyACE-PS5-GH-DDR modifications: Copyright (C) 2026 radicalten
 * Original AnyACE-PS5 and AnyPad-PS5 authors retain their respective credits.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */"""


def main(argv):
    if len(argv) != 3:
        print("usage: gen_web_page.py <index.html> <web_page.c>", file=sys.stderr)
        return 2
    data = Path(argv[1]).read_bytes()
    out = [GENERATED_NOTICE,
           "/* Generated from web/index.html by tools/gen_web_page.py. */",
           "const unsigned char web_page_html[] = {"]
    for i in range(0, len(data), 12):
        chunk = data[i:i + 12]
        out.append("  " + ", ".join("0x%02x" % b for b in chunk) + ",")
    out.append("};")
    out.append("const unsigned int web_page_html_len = sizeof web_page_html;")
    Path(argv[2]).write_text("\n".join(out) + "\n", encoding="utf-8")
    print("%s: %d bytes of page embedded" % (argv[2], len(data)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
