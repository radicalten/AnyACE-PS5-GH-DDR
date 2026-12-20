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

"""Verify that dist/ contains a current, internally consistent AnyACE ELF.

This intentionally checks the bytes embedded in the payload, not timestamps:
the generated web_page.c must match web/index.html, that exact page must be
present in the ELF, and the ELF must carry this source tree's version marker.
"""
from pathlib import Path
import hashlib
import re
import struct
import sys

ROOT = Path(__file__).resolve().parent.parent
failures = []


def check(condition, message):
    if not condition:
        failures.append(message)


def main():
    version_text = (ROOT / "src" / "version.h").read_text()
    match = re.search(r'^#define ANYPAD_VERSION "([^"]+)"', version_text, re.M)
    check(match is not None, "src/version.h has no ANYPAD_VERSION")
    if not match:
        return report()
    version = match.group(1)
    elf_path = ROOT / "dist" / f"AnyACE-PS5-{version}.elf"
    check(elf_path.is_file(), f"missing {elf_path.relative_to(ROOT)}")
    elves = sorted((ROOT / "dist").glob("*.elf"))
    check(elves == [elf_path], "dist must contain only the current ELF: " +
          ", ".join(p.name for p in elves))
    if not elf_path.is_file():
        return report()

    elf = elf_path.read_bytes()
    check(len(elf) >= 64 and elf[:4] == b"\x7fELF", "payload is not an ELF")
    if len(elf) >= 64 and elf[:4] == b"\x7fELF":
        check(elf[4] == 2, "payload is not ELF64")
        check(elf[5] == 1, "payload is not little-endian")
        check(struct.unpack_from("<H", elf, 16)[0] == 3, "payload is not a PIE (ET_DYN)")
        check(struct.unpack_from("<H", elf, 18)[0] == 62, "payload is not x86-64")

    marker = b"anypad-version " + version.encode() + b"\0"
    check(marker in elf, "ELF does not carry the current version marker " + repr(marker))
    markers = sorted(set(re.findall(rb"anypad-version ([^\x00]+)\x00", elf)))
    check(markers == [version.encode()],
          "ELF version markers must contain only " + version + "; got " + repr(markers))

    html = (ROOT / "web" / "index.html").read_bytes()
    check(html.count(b"</html>") == 1 and html.rstrip().endswith(b"</html>"),
          "web page has duplicate or trailing HTML closing markup")
    runtime_source = b"\n".join(
        p.read_bytes() for p in sorted((ROOT / "src").glob("*"))
        if p.is_file() and p.suffix in {".c", ".h"}
    )
    # The selector is removed from behavior, not merely hidden in the UI.
    # These checks cover the page, generated/embedded page, and C runtime.
    for label, data in (("web page", html), ("ELF", elf), ("C runtime", runtime_source)):
        check(b"psx_guitar" not in data, label + " still contains the removed PS1/PS2 mode field")
        check(b"syncPsxModeIfPreset" not in data, label + " still contains preset mode auto-switching")
        check(b"raphnet_set_psx_mode" not in data, label + " still contains the runtime mode setter")
        check(b"raphnet_psx_mode" not in data, label + " still contains the runtime mode getter")
    check(b"Controller wiring is always used" in html,
          "web page does not explain the fixed Controller binding")
    check(b"Controller wiring is always used" in elf,
          "ELF does not contain the fixed Controller binding explanation")
    for token in (b"remap_family_load", b"remap_family_save",
                  b"remap_decoder_load", b"remap_decoder_save",
                  b"raphnet_apply_decoder", b"usb_pads_set_family"): 
        check(token in runtime_source, "C runtime is missing DDR family/decoder support: " +
              token.decode())
    check(b"savedFamily = saved.family" in html and b"&family=" in html,
          "web page does not persist the selected controller family")
    check(b"savedDecoder" in html and b"&decoder=" in html and
          b"pr.id.startsWith(\"gc_ddr_\")" in html,
          "web page does not keep explicit DDR decoding independent of family")
    generated = (ROOT / "src" / "web_page.c").read_text()
    start = generated.find("const unsigned char web_page_html[] = {")
    check(start >= 0, "src/web_page.c has no web_page_html array")
    embedded = None
    if start >= 0:
        opening = generated.find("{", start)
        closing = generated.find("};", opening)
        check(opening >= 0 and closing > opening, "malformed web_page_html array")
        if opening >= 0 and closing > opening:
            values = re.findall(r"0x([0-9a-fA-F]{2})", generated[opening:closing])
            embedded = bytes(int(value, 16) for value in values)
            check(embedded == html, "src/web_page.c is stale; run python3 tools/gen_web_page.py web/index.html src/web_page.c")
    check(embedded is not None and embedded in elf,
          "ELF does not contain the exact current web/index.html bytes; rebuild it")

    # Eighteen visible canonical IDs plus three hidden compatibility aliases:
    # the original 19 IDs and two explicitly persistent safe-menu presets.
    required_ids = (
        "ps2_sg_gh1", "ps2_sg_gh2", "ps2_sg_safe_menu",
        "wii_lp_ps2_gh1_manual", "wii_lp_ps2_auto", "wii_lp_safe_menu",
        "ps2_ddr_ps2", "ps2_ddr_wii_gc", "ps2_ddr_wii_classic", "ps2_ddr_ps3_x360",
        "gc_ddr_wii_gc", "gc_ddr_ps2", "gc_ddr_wii_classic", "gc_ddr_ps3_x360",
        "wii_drum_default", "wii_drum_rpcs3", "wii_drum_ps2",
        "gen_default", "gen_ps2_gamepad", "gen_ps2_gh1", "gen_wii_gh",
    )
    retired_ids = (
        "ps2_sg_gh1_manual", "ps2_sg_gh2_gh3_manual", "ps2_sg_gh2_manual",
        "ps2_sg_plain", "ps2_sg_wii_gh", "ps2_sg_wii_rb",
        "ps2_sg_ps3_x360", "ps2_sg_ps5_menu",
        "wii_lp_wii_gh_rb", "wii_lp_wii_alt", "wii_lp_wii_gh", "wii_lp_wii_rb",
        "wii_lp_ps2_gh2_gh3_manual", "wii_lp_ps3_x360",
        "wii_lp_ps2_gh1_green_r2", "wii_lp_ps2_gh2_green_l2",
        "wii_lp_ps2_gh1", "wii_lp_ps2_gh2", "wii_lp_default",
    )
    # Match the complete JS property, not a substring: several retired IDs are
    # prefixes of their replacements.
    for preset_id in required_ids:
        required = b'id: "' + preset_id.encode() + b'"'
        check(required in html, "web page is missing required preset " + preset_id)
        check(required in elf, "ELF is missing required preset " + preset_id)
    for preset_id in retired_ids:
        retired = b'id: "' + preset_id.encode() + b'"'
        check(retired not in html, "web page still contains retired preset " + preset_id)
        check(retired not in elf, "ELF still contains retired preset " + preset_id)
    for label, data in (("web page", html), ("ELF", elf)):
        check(data.count(b'l2: "touchpad", touchpad: "ps"') == 2,
              label + " must contain the PS2 GH1+tap tilt/Star Power and Select/PS routes")
        check(data.count(b'r1: "ps", r2: "none", r3: "touchpad"') == 2,
              label + " must contain dedicated-only Wii PB/touchpad, Minus/PS, and fallback-R2 suppression in GH1+tap")
        check(data.count(b'r3: "touchpad" }, wh: "none", al: 1') == 1,
              label + " must contain Wii GH1 manual Whammy=None with held Left")
        check(data.count(b'r3: "touchpad" }, wh: "r2_to_ly_up" }') == 1,
              label + " must retain Wii tap Whammy=R2-to-Left-Stick-Y-up")
    for token in (
        b"const PRESET_ALIASES = {",
        b'aliasOf: "ps2_ddr_ps2"',
        b'aliasOf: "wii_drum_rpcs3"',
        b'aliasOf: "gen_default"',
        b"return findPreset(fam, id);",
        b"for (const pr of (GAME_PRESETS[fam] || []))",
    ):
        check(token in html, "web page is missing consolidated-preset behavior: " + repr(token))
        check(token in elf, "ELF is missing consolidated-preset behavior: " + repr(token))

    # Automatic startup navigation remains a temporary active-map override.
    # Separate Safe menu presets may be saved only with explicit, canonical,
    # family-matched intent. Check PS5 lifecycle ordering and that save policy.
    main_source = (ROOT / "src" / "ps5_main.c").read_text()

    def source_section(start, end):
        a = main_source.find(start)
        b = main_source.find(end, a + len(start)) if a >= 0 else -1
        check(a >= 0 and b > a, "missing PS5 startup section: " + start)
        return main_source[a:b] if a >= 0 and b > a else ""

    connect = source_section("static void on_connect(", "/* The automatic PS press")
    state = source_section("static void on_state(", "static void web_remap_apply")
    remap_get = source_section("static int web_remap_get(", "/* Sets the slot's remapping")
    remap_set = source_section("static int web_remap_set(", "static void guitar_startup_settings_changed")
    load_pos = connect.find("remap_load(&g_remap[slot].saved_map")
    activate_pos = connect.find("guitar_startup_activate(slot);")
    add_pos = connect.find("if (vpad_add(slot))")
    check(0 <= load_pos < activate_pos < add_pos,
          "on_connect must load the saved map and activate temporary menu mode before vpad_add")
    apply_pos = state.find("remap_apply(&g_remap[slot].map, &mapped)")
    update_pos = state.find("vpad_update(slot, &mapped)")
    check(0 <= apply_pos < update_pos,
          "on_state must apply the active map before vpad_update")
    check("remap_to_query(&g_remap[slot].saved_map" in remap_get and
          "return remap_to_query(&g_remap[slot].map" not in remap_get,
          "the remap editor must read the saved game map, not the temporary menu")
    check("refused to save temporary guitar menu" in remap_set and
          "remap_guitar_menu_save_allowed" in remap_set and
          "explicit_safe_menu" in remap_set and
          "g_remap[i].saved_map = r;" in remap_set and
          "g_remap[i].map = r;" in remap_set and
          "g_remap[i].startup_menu = 0;" in remap_set,
          "explicit saves must exit menu mode; temporary maps need exact persistent-preset intent")
    check(b"remap_guitar_menu_save_allowed" in runtime_source and
          b"guitar_menu_variant_equal" in runtime_source and
          b"GUITAR_MENU_FRETS_GREEN_ACCEPT" in runtime_source and
          b"previous_ps2_menu" in runtime_source and b"previous_wii_menu" in runtime_source and
          b"legacy_ps2_menu" in runtime_source and b"legacy_wii_analog" in runtime_source and
          b'guitar_menu_button(r, "r2", "cross")' in runtime_source and
          b'guitar_menu_button(r, "create", "triangle")' in runtime_source and
          b"safe_menu=1" in html and b"safe_menu=1" in elf and
          b'ax: ["lx", "ly", "none", "none"]' in html and
          b'touchpad: "ps"' in html and b'r1: "ps"' in html and b'r3: "ps"' in html,
          "persistent safe-menu intent, all legacy guards, requested fret routing, PS routing, and Wii analog routing must be present")
    for label, data in (("web page", html), ("ELF", elf)):
        check(b'r2: "cross", circle: "circle", triangle: "triangle", cross: "left", square: "right"' in data,
              label + " is missing the requested PS2 safe-menu fret spec")
        check(b'square: "cross", cross: "circle", create: "triangle", options: "left", circle: "right"' in data,
              label + " is missing the requested Wii safe-menu fret spec")
        check(b"Green = Cross/Accept" in data and b"Red = Circle/Reject" in data and
              b"Yellow = Triangle" in data and b"Blue = Left; Orange = Right" in data,
              label + " is missing the requested safe-menu banner text")
    check('} g_set = { 0, "auto", 1, 1 };' in main_source and
          "ps2_sg_menu=" in main_source and "wii_lp_menu=" in main_source,
          "both guitar startup settings must default to safe menu mode and persist")
    loader = main_source[main_source.index("static void settings_load(void)"):
                         main_source.index("static int settings_save(void)")]
    check(loader.count("line[13] ==") == 2,
          "startup settings must reject malformed/trailing values and retain safe defaults")
    for token in (b"startup_menu", b"ps2_sg_menu", b"wii_lp_menu"):
        check(token in runtime_source, "C runtime is missing guitar startup support: " + token.decode())
    for token in (b"startup_menu", b"ps2_sg_menu", b"wii_lp_menu", b"r-startup"):
        check(token in html, "web page is missing guitar startup support: " + token.decode())
        check(token in elf, "ELF is missing guitar startup support: " + token.decode())

    digest = hashlib.sha256(elf).hexdigest()

    print(f"version: {version}")
    print(f"ELF: {elf_path.relative_to(ROOT)} ({len(elf)} bytes)")
    print(f"SHA-256: {digest}")
    print(f"embedded web page: {len(html)} bytes, exact match" if embedded == html else "embedded web page: mismatch")
    return report()


def report():
    if failures:
        for failure in failures:
            print("FAIL: " + failure, file=sys.stderr)
        print(f"{len(failures)} build verification check(s) failed", file=sys.stderr)
        return 1
    print("build verification passed: ELF, version, embedded page, and presets are current")
    return 0


if __name__ == "__main__":
    sys.exit(main())
