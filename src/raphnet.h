/*
 * AnyACE-PS5-GH-DDR
 * Copyright (C) 2026 radicalten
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
 */

/* Raphnet Technologies adapters (VID 0x289B): the PS1/PS2 controller to
 * USB adapter (0x0044-0x0047), the WUSBMote v2 family (0x0028-0x002C,
 * 0x0080-0x0083: Wiimote extension controllers), the GC/N64 to USB v3
 * family (0x0017, 0x001D, 0x0020-0x0022, 0x0030-0x003D, 0x0060-0x0065,
 * 0x0090-0x0095: GameCube pads, GC/Wii DDR dance pads, N64 pads), and the
 * legacy V-USB WUSBMote (0x0010, 0x0012, 0x0014).
 *
 * Every gamepad-mode adapter presents the same 62-byte report descriptor:
 * report id 1, six 16-bit axes in the order X, Y, Rx, Ry, Rz, Z (0..32000,
 * 16000 centred) and 16 buttons. Which controller sits on the adapter
 * changes only what those bits mean: the firmware first maps the controller
 * into its own button positions (its mapping tables), so what arrives is
 * the layout SDL's controller database and RetroArch's autoconfigs describe.
 * A feature-report request (GET_CONTROLLER_TYPE, 0x06) answered on the
 * adapter's last HID interface says which controller is plugged in.
 *
 * The legacy WUSBMote sends an 8-byte report with no report id: X and Y as
 * bytes, three 10-bit axes (Rx, Ry, Rz) packed over bytes 2-5 and 16 buttons.
 */
#ifndef ANYPAD_RAPHNET_H
#define ANYPAD_RAPHNET_H

#include "pad.h"
#include "profiles.h"

#include <stdint.h>

#define RAPHNET_VID 0x289B

/* What GET_CONTROLLER_TYPE answers: legacy GC/N64 values (1..2) or
 * PAD_TYPE_* + 100 (gcn64tools requests.h). */
enum {
    RAPHNET_DECODER_AUTO = 0,       /* product-id default, then the probe answer */
    RAPHNET_DECODER_GAMECUBE = 1,   /* explicit Wii/GC Konami DDR report layout */
};

enum {
    RAPHNET_CTL_N64_LEGACY = 1,
    RAPHNET_CTL_GC_LEGACY = 2,
    RAPHNET_CTL_NONE = 100,
    RAPHNET_CTL_CLASSIC = 101,
    RAPHNET_CTL_N64 = 104,
    RAPHNET_CTL_GAMECUBE = 105,
    RAPHNET_CTL_NUNCHUK = 112,
    RAPHNET_CTL_CLASSIC_PRO = 113,
    RAPHNET_CTL_PSX_DIGITAL = 119,
    RAPHNET_CTL_PSX_ANALOG = 120,
    RAPHNET_CTL_PSX_NEGCON = 121,
    RAPHNET_CTL_WII_GUITAR = 127,
    RAPHNET_CTL_WII_DRUM = 130,
    RAPHNET_CTL_WII_TURNTABLE = 131,
    RAPHNET_CTL_PSX_ANALOG_GREEN = 153,
};

/* One control transfer, as usb_pads.c's control() does it. Returns the
 * bytes moved, -1 on failure. */
typedef int (*raphnet_xfer)(void *ud, uint8_t type, uint8_t req, uint16_t value,
                            uint16_t index, void *data, int len);

/* The profile: parse() reads the 62-byte (WUSBMote v2, PSX) or 8-byte
 * (legacy) reports; setup() picks a layout from the product id. */
extern const pad_profile raphnet_profile;

/* Feature reports: the adapter has no rumble we can reach from here. */

/* Asks the adapter's command interface which controller is on its port:
 * SET_REPORT of the 2-byte command (06 00), then GET_REPORT until the
 * answer comes back (a few transfers; the firmware answers in its main
 * loop). Returns the controller type (RAPHNET_CTL_*), 0 if it did not
 * answer. */
int raphnet_probe(raphnet_xfer xfer, void *ud, int iface);

/* Enables the PS1/PS2 adapter's "Auto-enable Analog mode" option (config
 * parameter 0x2B) so SG whammy travel is reported as a stick axis. Verifies
 * the current value first, writes only when needed, and returns 1 when on. */
int raphnet_psx_enable_analog(raphnet_xfer xfer, void *ud, int iface);

/* Tallies a probed controller type into ctx (the profile's parse and
 * usb_pads.c share the same bytes). Returns 1 if the type is one this file
 * knows, 0 if the context was left as it was. */
int raphnet_set_type(void *ctx, int type);

/* Rebuild the product-id default, then apply a probed type and an optional
 * saved DDR decoder. The explicit GC decoder is accepted only for WUSBMote v2
 * and GC/N64 v3 adapters; PS1/PS2 and legacy reports can never be switched into
 * a different instrument/layout mode by this API. Returns 1 only when the
 * explicit GC decoder was applied. */
int raphnet_apply_decoder(void *ctx, uint16_t pid, int probe_type, int decoder);

/* The probed controller type tallied into ctx (RAPHNET_CTL_*), 0 if the
 * adapter never answered. */
int raphnet_type_of(const void *ctx);

const char *raphnet_type_name(int type);

/* WUSBMote v2 adapters. */
int raphnet_is_v2(uint16_t pid);

/* Any Raphnet adapter with the command interface (WUSBMote v2, PS1/PS2,
 * and GC/N64 v3); legacy V-USB adapters have nothing to ask. */
int raphnet_has_probe(uint16_t pid);

/* True for GC/N64 v3 adapter PIDs. */
int raphnet_is_gcn64(uint16_t pid);

/* True for PS1/PS2 adapter PIDs. */
int raphnet_is_psx(uint16_t pid);

/* PS1/PS2 reports always use their native Controller wire order. Guitar,
 * dance-pad, and game-specific layouts are per-pad Remap profiles; there is
 * no saved instrument/Controller mode and no runtime mode-switch API. */

#endif
