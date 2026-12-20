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

/* Raphnet adapters. See raphnet.h for what the devices are and how the
 * adapter is asked which controller it carries.
 *
 * Every gamepad-mode adapter presents the same 62-byte report descriptor:
 * report id 1 with six little-endian 16-bit axes in the order X, Y, Rx,
 * Ry, Rz, Z, each 0..32000 with 16000 (0x3E80) at rest, then 16 buttons.
 * The firmware maps whatever controller is plugged in onto that frame
 * through its own lookup tables (dumped from the WUSBMote v2.2 firmware,
 * tables at 0x307 onwards), so the button positions below are that
 * firmware's wire layout. For the classic controller it is exactly the
 * DirectInput numbering RetroArch's configs describe for the adapter.
 *
 * What each layout means (report bytes after the id):
 *
 *  - Classic Controller / Classic Controller Pro:
 *      buttons word (report +13..14), positions as in classic_bits():
 *      0 Y, 1 B, 2 Select, 3 Start, 4 A, 5 X, 6 L, 7 R, 8 ZL, 9 ZR,
 *      10 Home, 12 Up, 13 Down, 14 Left, 15 Right; 11 unused.
 *      X/Y = left stick, Rx/Ry = right stick.
 *
 *  - Nunchuk (its own layout, not the classic one): C and Z arrive on
 *      button positions 14 (C) and 15 (Z) of the same word; X/Y = stick,
 *      the rest is accel the builders fold into the unused axes.
 *
 *  - Wii guitar (kind 27): the guitar's fret/strum/plus/minus bits land on
 *      positions 0..4 = G R Y B O (firmware table 0x34: G 0x10->bit0,
 *      R 0x40->bit1, Y 0x08->bit2, B 0x20->bit3, O 0x80->bit4),
 *      5 = strum down, 6 = Plus, 7 = Minus, 8 = strum up, 9 = PB;
 *      14/15 are the adapter's config flags, not buttons: ignore them.
 *      Axes (firmware builder 0xb4c against the Wii guitar's 6-byte
 *      frame; Dolphin Extension/Guitar.h confirms the frame): report
 *      +1..2 (X) = stick X, +3..4 (Y) = stick Y (the firmware pre-centres
 *      the stick, so rest = 16000). The frame carries the touchbar
 *      (+7..8, Ry) and the whammy (+11..12, Z) as 5-bit raw bars - the
 *      touchbar rests at 0x0F (bottom fret 0x1F, top fret 0x04), the
 *      whammy rests at 0 (full 0x1F) - and the firmware zeroes the
 *      unused axes (Rx, Rz), so the guitar reports no right stick.
 *      Offsets in this file's parse_* comments include the report id byte.
 *
 *  - Wii drum kit (kind 30): table 0x33: 0 G, 1 R, 2 Y, 3 B, 4 O, 5 Bass
 *      pedal (the pad's kick, on the "Bass" bit), 6 Plus, 7 Minus
 *      (firmware table: 0x10->0, 0x40->1, 0x20->2, 0x08->3, 0x80->4,
 *      0x04->5, 0x400->6, 0x1000->7). Axes: X/Y stick = report +1..4.
 *
 *  - Wii turntable (kind 31): table 0x35 (dumped from the firmware at
 *      0x39F) gives 9 buttons; the inputs are the frame's button bytes
 *      (byte4/byte5 swapped into the word), so the outputs are, in order:
 *      0 Left Green, 1 Left Red, 2 Left Blue, 3 Right Green, 4 Right Red,
 *      5 Right Blue, 6 Euphoria, 7 Minus, 8 Plus (Dolphin
 *      Extension/Turntable.h button bits match every input mask).
 *      Axes: the builder (0xf70) writes report +1..2 = stick X, +3..4 =
 *      stick Y (both pre-centred), +5..6/+7..8 = unused fields that rest
 *      at centre, +9..10 (Rz) and +11..12 (Z) = mixed turntable/dial/
 *      crossfade bits of frame bytes 2/3 (not clean axes; left alone).
 *
 *  - PS1/PS2 adapter (0x0044-47, same 62-byte frame, built by the
 *      psx2usb firmware's own builders 0xedc/0xdd4/0xfb0):
 *      bits: 0 Square, 1 Cross, 2 Circle, 3 Triangle, 4 Start, 5 Select,
 *      6 L1, 7 R1, 8 L2, 9 R2, 10 L3, 11 R3, 12 Up, 13 Down, 14 Left,
 *      15 Right (remap table @0x2a8, verified). Axes report +1..8 are four
 *      16-bit axes at centre 0x3E80; the analog builder scales the padded
 *      frame bytes 3..6 by x125 (0xedc) and the digital/negcon builder
 *      scales by x125/x62 with the pad bytes (0xdd4); with the remap table
 *      the wire order is X, Y, Rx, Ry as the descriptor says.
 *      Button bits always pass through in this native Controller wire order
 *      (psx_bits). Guitar, dance-pad, and other game-specific layouts are
 *      selectable per-pad Remap profiles; there is no instrument mode toggle.
 *
 *  - Legacy WUSBMote v1.2/v1.3 (PIDs 0x10/0x12/0x14): 8-byte report, no
 *      id, no probe, from the v1.3 firmware source (wusbmote repo,
 *      i2c_gamepad.c): b0 X (0x80 centred), b1 Y (inverted on the wire
 *      already: reported as (raw^0xFF) so high = up), b2..b3 = Rx 10-bit
 *      low byte + 2 bits of b3, b3 top bits + b4 low = Ry, b4 top 4 +
 *      b5 = Rz: laid out as rx = b2 | ((b3&3)<<8), ry = (b3>>2 & 0x3F) |
 *      ((b4&0x0F)<<6)? No: the firmware's own packing (setLastValues):
 *        [2] = rx&0xFF, [3] = rx>>8 | (ry<<2)&0xFC,
 *        [4] = ry>>6 | (rz<<4)&0xF0, [5] = rz>>4,
 *      i.e. three 10-bit axes packed little-endian across bytes 2-5.
 *      b6 = buttons low (bit0 Start, 1 Y, 2 X, 3 B, 4 A, 5 L, 6 R, 7 ZR),
 *      b7 = buttons high (bit0 Up, 1 Down, 2 Right, 3 Left, 4 ZL,
 *      5 Select, 6 Home).
 */
#include "raphnet.h"
#include "log.h"
#include "util.h"

#include <string.h>
#include <unistd.h>                 /* usleep in the probe */

enum {
    LAYOUT_V2_CLASSIC = 1,          /* WUSBMote v2: Classic / Classic Pro */
    LAYOUT_V2_GUITAR,               /* WUSBMote v2: Wii guitar */
    LAYOUT_V2_DRUM,                 /* WUSBMote v2: Wii drum kit */
    LAYOUT_V2_TURNTABLE,            /* WUSBMote v2: DJ Hero turntable */
    LAYOUT_PSX,                     /* PS1/PS2 controller */
    LAYOUT_LEGACY,                  /* WUSBMote v1.x: 8-byte report, no id */
    LAYOUT_V2_NUNCHUK,              /* WUSBMote v2: Nunchuk */
    LAYOUT_V3_GC,                   /* GC/N64 v3: GameCube pad / Wii+GC DDR dance pad */
    LAYOUT_V3_N64,                  /* GC/N64 v3: Nintendo 64 pad */
};

typedef struct {
    uint8_t layout;
    uint8_t type;               /* last RAPHNET_CTL_* seen, 0 unknown */
} raphnet_ctx;

_Static_assert(sizeof(raphnet_ctx) <= PROFILE_CTX_MAX, "raphnet context too large");

static const uint16_t k_ids[][2] = {
    { 0x289B, 0x0044 }, { 0x289B, 0x0045 }, { 0x289B, 0x0046 }, { 0x289B, 0x0047 },  /* PSX */
    { 0x289B, 0x0028 }, { 0x289B, 0x0029 }, { 0x289B, 0x002A },                      /* WUSBMote v2.0 */
    { 0x289B, 0x002B }, { 0x289B, 0x002C },                                          /* WUSBMote v2.1 */
    { 0x289B, 0x0080 }, { 0x289B, 0x0081 }, { 0x289B, 0x0082 }, { 0x289B, 0x0083 },  /* WUSBMote v2.2 */
    { 0x289B, 0x0010 }, { 0x289B, 0x0012 }, { 0x289B, 0x0014 },                      /* WUSBMote legacy */
    /* GC/N64 to USB v3.x (GameCube pads, Wii/GC DDR dance pads, N64 pads) */
    { 0x289B, 0x0017 }, { 0x289B, 0x001D },                                          /* v3.0-v3.3 */
    { 0x289B, 0x0020 }, { 0x289B, 0x0021 }, { 0x289B, 0x0022 },                      /* v3.2-v3.3 */
    { 0x289B, 0x0030 }, { 0x289B, 0x0031 },                                          /* v3.3 2P */
    { 0x289B, 0x0032 }, { 0x289B, 0x0033 }, { 0x289B, 0x0034 },                      /* v3.4 1P */
    { 0x289B, 0x0035 }, { 0x289B, 0x0036 }, { 0x289B, 0x0037 },                      /* v3.4 2P */
    { 0x289B, 0x0038 }, { 0x289B, 0x0039 }, { 0x289B, 0x003A },                      /* v3.5 1P */
    { 0x289B, 0x003B }, { 0x289B, 0x003C }, { 0x289B, 0x003D },                      /* v3.5 2P */
    { 0x289B, 0x0060 }, { 0x289B, 0x0061 }, { 0x289B, 0x0062 },                      /* v3.6 1P */
    { 0x289B, 0x0063 }, { 0x289B, 0x0064 }, { 0x289B, 0x0065 },                      /* v3.6 2P */
    { 0x289B, 0x0090 }, { 0x289B, 0x0091 }, { 0x289B, 0x0092 },                      /* v3.7 1P */
    { 0x289B, 0x0093 }, { 0x289B, 0x0094 }, { 0x289B, 0x0095 },                      /* v3.7 2P */
};

/* ---- the probed controller type ------------------------------------------ */

int raphnet_is_v2(uint16_t pid)
{
    switch (pid) {
    case 0x0028: case 0x0029: case 0x002A:
    case 0x002B: case 0x002C:
    case 0x0080: case 0x0081: case 0x0082: case 0x0083:
        return 1;
    default:
        return 0;
    }
}

int raphnet_is_psx(uint16_t pid)
{
    return pid >= 0x0044 && pid <= 0x0047;
}

int raphnet_is_gcn64(uint16_t pid)
{
    switch (pid) {
    case 0x0017: case 0x001D:
    case 0x0020: case 0x0021: case 0x0022:
    case 0x0030: case 0x0031: case 0x0032: case 0x0033:
    case 0x0034: case 0x0035: case 0x0036: case 0x0037:
    case 0x0038: case 0x0039: case 0x003A: case 0x003B:
    case 0x003C: case 0x003D:
    case 0x0060: case 0x0061: case 0x0062: case 0x0063:
    case 0x0064: case 0x0065:
    case 0x0090: case 0x0091: case 0x0092: case 0x0093:
    case 0x0094: case 0x0095:
        return 1;
    default:
        return 0;
    }
}

int raphnet_has_probe(uint16_t pid)
{
    return raphnet_is_v2(pid) || raphnet_is_psx(pid) || raphnet_is_gcn64(pid);
}

int raphnet_type_of(const void *ctx)
{
    const raphnet_ctx *c = (const raphnet_ctx *)ctx;
    return c ? (int)c->type : 0;
}

const char *raphnet_type_name(int type)
{
    switch (type) {
    case 0:                         return "none";
    case RAPHNET_CTL_CLASSIC:       return "Classic Controller";
    case RAPHNET_CTL_CLASSIC_PRO:   return "Classic Controller Pro";
    case RAPHNET_CTL_NUNCHUK:       return "Nunchuk";
    case RAPHNET_CTL_N64_LEGACY:
    case RAPHNET_CTL_N64:           return "N64 controller";
    case RAPHNET_CTL_GC_LEGACY:
    case RAPHNET_CTL_GAMECUBE:      return "GameCube pad / DDR mat";
    case RAPHNET_CTL_PSX_DIGITAL:   return "PSX digital pad";
    case RAPHNET_CTL_PSX_ANALOG:    return "PSX analog pad (DualShock)";
    case RAPHNET_CTL_PSX_NEGCON:    return "PSX neGcon";
    case RAPHNET_CTL_WII_GUITAR:    return "Wii guitar";
    case RAPHNET_CTL_WII_DRUM:      return "Wii drum kit";
    case RAPHNET_CTL_WII_TURNTABLE: return "Wii turntable";
    case RAPHNET_CTL_PSX_ANALOG_GREEN: return "PSX analog joystick";
    default:                        return "controller";
    }
}

/* Records the controller type the adapter reported (RAPHNET_CTL_*). Returns
 * 1 when the type changes the layout this profile reads. */
int raphnet_set_type(void *ctx0, int type)
{
    raphnet_ctx *c = ctx0;
    uint8_t lay;

    switch (type) {
    case RAPHNET_CTL_WII_GUITAR: lay = LAYOUT_V2_GUITAR; break;
    case RAPHNET_CTL_WII_DRUM:   lay = LAYOUT_V2_DRUM; break;
    case RAPHNET_CTL_WII_TURNTABLE: lay = LAYOUT_V2_TURNTABLE; break;
    case RAPHNET_CTL_PSX_DIGITAL:
    case RAPHNET_CTL_PSX_ANALOG:
    case RAPHNET_CTL_PSX_NEGCON:
    case RAPHNET_CTL_PSX_ANALOG_GREEN:
        lay = LAYOUT_PSX; break;
    case RAPHNET_CTL_CLASSIC:
    case RAPHNET_CTL_CLASSIC_PRO:
        lay = LAYOUT_V2_CLASSIC; break;
    case RAPHNET_CTL_NUNCHUK:
        lay = LAYOUT_V2_NUNCHUK; break;
    case RAPHNET_CTL_GC_LEGACY:
    case RAPHNET_CTL_GAMECUBE:
        lay = LAYOUT_V3_GC; break;
    case RAPHNET_CTL_N64_LEGACY:
    case RAPHNET_CTL_N64:
        lay = LAYOUT_V3_N64; break;
    default:
        return 0;
    }
    if (c->type == (uint8_t)type) return 0;
    c->type = (uint8_t)type;
    /* Never change a legacy adapter's layout: it has no probe. */
    if (c->layout != LAYOUT_LEGACY) c->layout = lay;
    return 1;
}

/* ---- the probe ----------------------------------------------------------- */

/* Asks the adapter which controller is on its port: SET_REPORT with the
 * 2-byte command {0x06, channel 0} on the command interface (the one with
 * the 21-byte report descriptor), then GET_REPORT of the same feature
 * report until the answer {0x06, 0x00, TYPE} comes back. This is what
 * gcn64tools' rnt_send_cmd/rnt_poll_result do: feature report id 0 both
 * ways (wValue 0x0300), the SET padded to the full report size (63
 * bytes: hidapi sends report_size bytes, not the 2 command bytes), and a
 * poll loop because the firmware answers from its main loop - the first
 * reply can be stale or empty. A GET that the firmware rejects outright
 * falls back to wValue 0x0100 (report type "input"), which some builds
 * answer instead. Returns the controller type (RAPHNET_CTL_*), 0 if the
 * adapter did not answer. */
int raphnet_probe(raphnet_xfer xfer, void *ud, int iface)
{
    unsigned char cmd[64];
    unsigned char buf[64];
    int tries, n;

    memset(cmd, 0, sizeof cmd);
    cmd[0] = 0x06;                  /* RQ_GET_CONTROLLER_TYPE */
    cmd[1] = 0x00;                  /* channel 0 */
    if (xfer(ud, 0x21, 0x09, 0x0300, (uint16_t)iface, cmd, 63) < 0) return 0;

    for (tries = 0; tries < 30; tries++) {
        memset(buf, 0, sizeof buf);
        n = xfer(ud, 0xA1, 0x01, 0x0300, (uint16_t)iface, buf, (int)sizeof buf);
        if (n < 0) {
            memset(buf, 0, sizeof buf);
            n = xfer(ud, 0xA1, 0x01, 0x0100, (uint16_t)iface, buf, (int)sizeof buf);
            if (n < 0) return 0;
        }
        if (buf[0] == 0x06 && buf[1] == 0x00) return buf[2] ? (int)buf[2] : RAPHNET_CTL_NONE;
        usleep(5000);
    }
    return 0;
}

/* Raphnet command interface: SET_REPORT feature command, then poll the
 * feature response. The command interface uses the same report ID 0 and
 * 63-byte SET_REPORT as raphnet_probe(). */
enum {
    RAPHNET_RQ_SET_CONFIG_PARAM = 0x01,
    RAPHNET_RQ_GET_CONFIG_PARAM = 0x02,
    RAPHNET_CFG_AUTO_ENABLE_ANALOG = 0x2B,
};

static int raphnet_cmd_result(raphnet_xfer xfer, void *ud, int iface,
                              const unsigned char *cmd, int cmd_len,
                              unsigned char response_cmd, unsigned char response_param,
                              unsigned char *response, int response_max)
{
    unsigned char padded[64], buf[64];
    int tries, n;

    if (cmd_len <= 0 || cmd_len > 63) return 0;
    memset(padded, 0, sizeof padded);
    memcpy(padded, cmd, (size_t)cmd_len);
    if (xfer(ud, 0x21, 0x09, 0x0300, (uint16_t)iface, padded, 63) < 0) return 0;

    for (tries = 0; tries < 30; tries++) {
        memset(buf, 0, sizeof buf);
        n = xfer(ud, 0xA1, 0x01, 0x0300, (uint16_t)iface, buf, (int)sizeof buf);
        if (n < 0) {
            memset(buf, 0, sizeof buf);
            n = xfer(ud, 0xA1, 0x01, 0x0100, (uint16_t)iface, buf, (int)sizeof buf);
            if (n < 0) return 0;
        }
        if (n >= 2 && buf[0] == response_cmd && buf[1] == response_param) {
            int copy = n < response_max ? n : response_max;
            if (response && copy > 0) memcpy(response, buf, (size_t)copy);
            return n;
        }
        usleep(5000);
    }
    return 0;
}

static int raphnet_psx_get_config(raphnet_xfer xfer, void *ud, int iface,
                                  unsigned char param, unsigned char *value)
{
    unsigned char cmd[2] = { RAPHNET_RQ_GET_CONFIG_PARAM, param };
    unsigned char response[64];
    int n = raphnet_cmd_result(xfer, ud, iface, cmd, sizeof cmd,
                               RAPHNET_RQ_GET_CONFIG_PARAM, param,
                               response, sizeof response);

    if (n < 3) return 0;
    *value = response[2];
    return 1;
}

int raphnet_psx_enable_analog(raphnet_xfer xfer, void *ud, int iface)
{
    unsigned char value = 0;
    unsigned char cmd[3] = { RAPHNET_RQ_SET_CONFIG_PARAM,
                             RAPHNET_CFG_AUTO_ENABLE_ANALOG, 1 };
    unsigned char response[64];
    int n;

    if (!xfer) return 0;
    if (raphnet_psx_get_config(xfer, ud, iface, RAPHNET_CFG_AUTO_ENABLE_ANALOG, &value) && value)
        return 1;

    n = raphnet_cmd_result(xfer, ud, iface, cmd, sizeof cmd,
                           RAPHNET_RQ_SET_CONFIG_PARAM, RAPHNET_CFG_AUTO_ENABLE_ANALOG,
                           response, sizeof response);
    if (!n) return 0;
    return raphnet_psx_get_config(xfer, ud, iface, RAPHNET_CFG_AUTO_ENABLE_ANALOG, &value) && value;
}

/* ---- the profile --------------------------------------------------------- */

/* A 16-bit axis centred on 0x3E80 (16000): 0x3E80 = 128, each side spans
 * 0x3E80 to 0 or 0x7D00, scaled to 0..255. The firmware always emits
 * unsigned offset values here (the builders subtract 0xC180 = add 0x3E80
 * to a signed value), so no sign-magnitude games are needed. */
static uint8_t axis8(unsigned v)
{
    int s;

    if (v > 0x7D00) v = 0x7D00;
    s = ((int)v - 0x3E80) * 255 / 0x3E80;
    s += 128;
    if (s < 0) s = 0;
    if (s > 255) s = 255;
    return (uint8_t)s;
}


/* The Wii guitar carries its touchbar and whammy as unipolar bars, both
 * 5-bit raw values in the frame (Dolphin Extension/Guitar.h: the touchbar
 * rests at 0x0F, full at 0x1F; the whammy rests at 0, full at 0x1F). The
 * adapter may scale them into a 16-bit axis instead of leaving them raw;
 * either reading says the same thing - nothing at rest, full at the top.
 * `rest` and `full` are in the raw form's units (0..31). */
static uint8_t guitar_bar(unsigned v, unsigned rest, unsigned full)
{
    if (v > 0x40) {                     /* a scaled 16-bit axis */
        if (v <= 0x3E80) return 0;
        if (v >= 0x7D00) return 255;
        return (uint8_t)((v - 0x3E80) * 255u / 0x3E80u);
    }
    if (v <= rest) return 0;
    if (v >= full) return 255;
    return (uint8_t)((v - rest) * 255u / (full - rest));
}

/* A 10-bit legacy axis centred on 0x200. */
static uint8_t axis10(unsigned v)
{
    int s = ((int)v - 0x200) * 255 / 0x200 + 128;

    if (s < 0) s = 0;
    if (s > 255) s = 255;
    return (uint8_t)s;
}

/* Classic Controller button word, as the firmware's table 0x31 maps the
 * raw Wii classic word (inverted: pressed = 0) onto these positions:
 *   0 Y, 1 B, 2 Select(-), 3 Start(+), 4 A, 5 X, 6 L, 7 R, 8 ZL, 9 ZR,
 *   10 Home, 11 unused, 12 Up, 13 Down, 14 Left, 15 Right.
 * Faces follow the house convention (anyace switch_parse): A = Circle,
 * B = Cross, X = Triangle, Y = Square. */
static uint32_t classic_bits(unsigned b)
{
    uint32_t o = 0;

    if (b & 0x0001) o |= PAD_SQUARE;      /* Y (left) */
    if (b & 0x0002) o |= PAD_CROSS;        /* B (bottom) */
    if (b & 0x0004) o |= PAD_CREATE;       /* Select / - */
    if (b & 0x0008) o |= PAD_OPTIONS;      /* Start / + */
    if (b & 0x0010) o |= PAD_CIRCLE;       /* A (right) */
    if (b & 0x0020) o |= PAD_TRIANGLE;     /* X (top) */
    if (b & 0x0040) o |= PAD_L1;           /* L */
    if (b & 0x0080) o |= PAD_R1;           /* R */
    if (b & 0x0100) o |= PAD_L2;           /* ZL */
    if (b & 0x0200) o |= PAD_R2;           /* ZR */
    if (b & 0x0400) o |= PAD_PS;           /* Home */
    if (b & 0x1000) o |= PAD_UP;
    if (b & 0x2000) o |= PAD_DOWN;
    if (b & 0x4000) o |= PAD_LEFT;
    if (b & 0x8000) o |= PAD_RIGHT;
    return o;
}

/* PS1/PS2 adapter button word (remap table @0x2a8 in psx2usb 1.0.3):
 *   0 Square, 1 Cross, 2 Circle, 3 Triangle, 4 Start, 5 Select,
 *   6 L1, 7 R1, 8 L2, 9 R2, 10 L3, 11 R3, 12 Up, 13 Down, 14 Left,
 *   15 Right. */
static uint32_t psx_bits(unsigned b)
{
    uint32_t o = 0;

    if (b & 0x0001) o |= PAD_SQUARE;
    if (b & 0x0002) o |= PAD_CROSS;
    if (b & 0x0004) o |= PAD_CIRCLE;
    if (b & 0x0008) o |= PAD_TRIANGLE;
    if (b & 0x0010) o |= PAD_OPTIONS;      /* Start */
    if (b & 0x0020) o |= PAD_TOUCHPAD;    /* Select */
    if (b & 0x0040) o |= PAD_L1;
    if (b & 0x0080) o |= PAD_R1;
    if (b & 0x0100) o |= PAD_L2;
    if (b & 0x0200) o |= PAD_R2;
    if (b & 0x0400) o |= PAD_L3;
    if (b & 0x0800) o |= PAD_R3;
    if (b & 0x1000) o |= PAD_UP;
    if (b & 0x2000) o |= PAD_DOWN;
    if (b & 0x4000) o |= PAD_LEFT;
    if (b & 0x8000) o |= PAD_RIGHT;
    return o;
}

/* Wii guitar: firmware table 0x34 gives fret/strum/plus/minus/PB bits in
 * positions 0..9 (see the file comment); 14/15 are config flags, not
 * buttons.
 *
 * v4 keeps one source-label contract for bits 0..8 in both parser paths.
 * These are the same labels classic_bits() produces when a WUSBMote does
 * not answer the controller-type probe and stays in its Classic fallback:
 *
 *   Green Square, Red Cross, Yellow Create, Blue Options, Orange Circle,
 *   strum down Triangle, Plus L1, Minus R1, strum up L2.
 *
 * Game presets can therefore use the labels shown on the Remap screen
 * regardless of whether the probe selected this dedicated guitar parser.
 * PB (bit 9) stays on R3 here rather than the fallback's R2 so it cannot
 * pull the analog whammy trigger to full travel. Game presets route dedicated
 * PB/R3 to touchpad for Star Power and suppress digital/fallback R2 as a button;
 * fallback PB deliberately remains outside the Star Power mapping because R2 is
 * shared with the existing whammy router.
 *
 * The stick is on X/Y (read by raphnet_parse); the guitar has no right
 * stick, so the firmware leaves Rx and Rz zeroed, and both are reported as
 * centred. The touchbar (Ry, report +7..8) and the whammy (Z, report
 * +11..12) are unipolar bars: touchbar rest = 0x0F of 0..31, whammy rest =
 * 0 (full = 0x1F). They are read as analog L2/R2 travel, not extra button
 * bits. guitar_bar() accepts either raw 0..31 or a scaled 16-bit axis. */
static void parse_guitar(const unsigned char *r, pad_state *st)
{
    unsigned b = (unsigned)r[13] | (unsigned)r[14] << 8;
    unsigned touch = (unsigned)r[7] | (unsigned)r[8] << 8;
    unsigned wham = (unsigned)r[11] | (unsigned)r[12] << 8;

    if (b & 0x0001) st->buttons |= PAD_SQUARE;     /* green */
    if (b & 0x0002) st->buttons |= PAD_CROSS;      /* red */
    if (b & 0x0004) st->buttons |= PAD_CREATE;     /* yellow */
    if (b & 0x0008) st->buttons |= PAD_OPTIONS;    /* blue */
    if (b & 0x0010) st->buttons |= PAD_CIRCLE;     /* orange */
    if (b & 0x0020) st->buttons |= PAD_TRIANGLE;   /* strum down */
    if (b & 0x0040) st->buttons |= PAD_L1;         /* Plus */
    if (b & 0x0080) st->buttons |= PAD_R1;         /* Minus */
    if (b & 0x0100) st->buttons |= PAD_L2;         /* strum up */
    if (b & 0x0200) st->buttons |= PAD_R3;         /* PB / star power */

    st->r2 = guitar_bar(wham, 0x00, 0x1F);         /* whammy, rest = 0 */
    st->l2 = guitar_bar(touch, 0x0F, 0x1F);        /* touchbar, rest = 0x0F */
}

/* Wii drum kit: table 0x33: 0 Green, 1 Red, 2 Yellow, 3 Blue, 4 Orange,
 * 5 Bass pedal, 6 Plus, 7 Minus. Faces per house convention, pedal on L3
 * (a kick needs a button that is not a fret), Plus/Minus as usual. */
static void parse_drums(const unsigned char *r, pad_state *st)
{
    unsigned b = (unsigned)r[13] | (unsigned)r[14] << 8;

    if (b & 0x0001) st->buttons |= PAD_CROSS;      /* green (red pad on kit) */
    if (b & 0x0002) st->buttons |= PAD_CIRCLE;     /* red */
    if (b & 0x0004) st->buttons |= PAD_TRIANGLE;   /* yellow */
    if (b & 0x0008) st->buttons |= PAD_SQUARE;     /* blue */
    if (b & 0x0010) st->buttons |= PAD_L1;         /* orange (green cymbal) */
    if (b & 0x0020) st->buttons |= PAD_L3;         /* bass pedal */
    if (b & 0x0040) st->buttons |= PAD_OPTIONS;    /* Plus */
    if (b & 0x0080) st->buttons |= PAD_CREATE;     /* Minus */
}

/* DJ Hero turntable: firmware table 0x35 (0x39F) gives 9 buttons in this
 * output order (the input masks line up with Dolphin's button bits, so
 * the identities are certain): 0..5 = the six scratch buttons, 6 =
 * Euphoria, 7 = Minus, 8 = Plus. Six coloured buttons on the four face
 * buttons + L1/R1, Euphoria (a gameplay button, never the system
 * button) on R3, Minus/Plus on Create/Options as everywhere else. The
 * stick arrives on X/Y via raphnet_parse. */
static void parse_turntable(const unsigned char *r, pad_state *st)
{
    unsigned b = (unsigned)r[13] | (unsigned)r[14] << 8;

    if (b & 0x0001) st->buttons |= PAD_CROSS;      /* out 0: left green */
    if (b & 0x0002) st->buttons |= PAD_CIRCLE;     /* out 1: left red */
    if (b & 0x0004) st->buttons |= PAD_TRIANGLE;   /* out 2: left blue */
    if (b & 0x0008) st->buttons |= PAD_SQUARE;     /* out 3: right green */
    if (b & 0x0010) st->buttons |= PAD_L1;         /* out 4: right red */
    if (b & 0x0020) st->buttons |= PAD_R1;         /* out 5: right blue */
    if (b & 0x0040) st->buttons |= PAD_R3;         /* out 6: Euphoria */
    if (b & 0x0080) st->buttons |= PAD_CREATE;     /* out 7: Minus */
    if (b & 0x0100) st->buttons |= PAD_OPTIONS;    /* out 8: Plus */
}

/* Nunchuk: C and Z arrive as bits 14 and 15 of the button word (the
 * adapter's nunchuk table 0x31 maps them there). C = Circle, Z = Cross
 * - the A/B shape of the nunchuk. The stick is on X/Y, read by
 * raphnet_parse. */
static void parse_nunchuk(const unsigned char *r, pad_state *st)
{
    unsigned b = (unsigned)r[13] | (unsigned)r[14] << 8;

    if (b & 0x4000) st->buttons |= PAD_CIRCLE;     /* C */
    if (b & 0x8000) st->buttons |= PAD_CROSS;      /* Z */
}

/* GameCube controller & Wii/GC DDR dance pad (Mario Mix Action Pad, Wii
 * Hottest Party DDR Mat) on Raphnet GC/N64 to USB v3.x. Verified against
 * raphnet/gc_n64_usb-v3 mappings.c (map_gc_default) and usbpad.c:
 *   0 A, 1 B, 2 Z, 3 Start, 4 L, 5 R, 7 X, 8 Y,
 *   10 Up, 11 Down, 12 Left, 13 Right.
 * Faces match libretro Dolphin descGC[] and RetroPad: A->Circle, B->Cross,
 * X->Triangle, Y->Square, Z->R1, Start->Options, L/R->L2/R2, D-pad->D-pad.
 * Analog L/R sliders arrive on report +9..10 and +11..12 (16000..32000). */
static void parse_gc(const unsigned char *r, pad_state *st)
{
    unsigned b = (unsigned)r[13] | (unsigned)r[14] << 8;
    unsigned lt = (unsigned)r[9] | (unsigned)r[10] << 8;
    unsigned rt = (unsigned)r[11] | (unsigned)r[12] << 8;

    if (b & 0x0001) st->buttons |= PAD_CIRCLE;     /* A (Confirm on GC/Wii DDR) */
    if (b & 0x0002) st->buttons |= PAD_CROSS;      /* B (Cancel on GC/Wii DDR) */
    if (b & 0x0004) st->buttons |= PAD_R1;         /* Z (Minus on GC/Wii DDR) */
    if (b & 0x0008) st->buttons |= PAD_OPTIONS;    /* Start / Plus */
    if (b & 0x0010) st->buttons |= PAD_L2;         /* L digital */
    if (b & 0x0020) st->buttons |= PAD_R2;         /* R digital */
    if (b & 0x0080) st->buttons |= PAD_TRIANGLE;   /* X */
    if (b & 0x0100) st->buttons |= PAD_SQUARE;     /* Y */
    if (b & 0x0400) st->buttons |= PAD_UP;
    if (b & 0x0800) st->buttons |= PAD_DOWN;
    if (b & 0x1000) st->buttons |= PAD_LEFT;
    if (b & 0x2000) st->buttons |= PAD_RIGHT;

    st->l2 = guitar_bar(lt, 0, 0x1F);
    st->r2 = guitar_bar(rt, 0, 0x1F);
    if ((b & 0x0010) && st->l2 < 255) st->l2 = 255;
    if ((b & 0x0020) && st->r2 < 255) st->r2 = 255;
}

/* N64 controller on Raphnet GC/N64 to USB v3.x (map_n64_default):
 *   0 A, 1 B, 2 Z, 3 Start, 4 L, 5 R, 6 C-Up, 7 C-Down, 8 C-Left, 9 C-Right,
 *   10 Up, 11 Down, 12 Left, 13 Right. */
static void parse_n64(const unsigned char *r, pad_state *st)
{
    unsigned b = (unsigned)r[13] | (unsigned)r[14] << 8;

    if (b & 0x0001) st->buttons |= PAD_CROSS;      /* A */
    if (b & 0x0002) st->buttons |= PAD_SQUARE;     /* B */
    if (b & 0x0004) st->buttons |= PAD_L2;         /* Z */
    if (b & 0x0008) st->buttons |= PAD_OPTIONS;    /* Start */
    if (b & 0x0010) st->buttons |= PAD_L1;         /* L */
    if (b & 0x0020) st->buttons |= PAD_R1;         /* R */
    if (b & 0x0040) st->ry = 0;                    /* C-Up */
    if (b & 0x0080) st->ry = 255;                  /* C-Down */
    if (b & 0x0100) st->rx = 0;                    /* C-Left */
    if (b & 0x0200) st->rx = 255;                  /* C-Right */
    if (b & 0x0400) st->buttons |= PAD_UP;
    if (b & 0x0800) st->buttons |= PAD_DOWN;
    if (b & 0x1000) st->buttons |= PAD_LEFT;
    if (b & 0x2000) st->buttons |= PAD_RIGHT;
    if (b & 0x0004) st->l2 = 255;
}

/* A legacy WUSBMote report: 8 bytes, no report id, no probe. See the file
 * comment for the layout taken from the v1.3 firmware's own packer. */
static void parse_legacy(const unsigned char *r, pad_state *st)
{
    unsigned rx = (unsigned)r[2] | ((unsigned)r[3] & 0x03) << 8;
    unsigned ry = ((unsigned)r[3] >> 2) | ((unsigned)r[4] & 0x0F) << 6;
    unsigned rz = ((unsigned)r[4] >> 4) | (unsigned)r[5] << 4;
    unsigned b6 = r[6], b7 = r[7];

    st->lx = r[0];
    st->ly = r[1];                  /* firmware already sends inverted Y */
    st->rx = axis10(rx);
    st->ry = axis10(ry);
    (void)rz;                       /* Rz: the L trigger slider on classic */
    if (b6 & 0x01) st->buttons |= PAD_OPTIONS;     /* Start */
    if (b6 & 0x02) st->buttons |= PAD_SQUARE;      /* Y */
    if (b6 & 0x04) st->buttons |= PAD_TRIANGLE;    /* X */
    if (b6 & 0x08) st->buttons |= PAD_CROSS;       /* B */
    if (b6 & 0x10) st->buttons |= PAD_CIRCLE;      /* A */
    if (b6 & 0x20) st->buttons |= PAD_L1;          /* L */
    if (b6 & 0x40) st->buttons |= PAD_R1;          /* R */
    if (b6 & 0x80) st->buttons |= PAD_R2;          /* ZR */
    if (b7 & 0x01) st->buttons |= PAD_UP;
    if (b7 & 0x02) st->buttons |= PAD_DOWN;
    if (b7 & 0x04) st->buttons |= PAD_RIGHT;
    if (b7 & 0x08) st->buttons |= PAD_LEFT;
    if (b7 & 0x10) st->buttons |= PAD_L2;          /* ZL */
    if (b7 & 0x20) st->buttons |= PAD_CREATE;      /* Select */
    if (b7 & 0x40) st->buttons |= PAD_PS;          /* Home */
}

/* A trigger pressed as a button is a full pull. The PS2 reads L2/R2 as
 * pressure fed from the analog travel, so a bare button bit with 0 travel
 * is invisible to it — the green fret of an SG guitar is the R2 wire and
 * needs this for the fixed Controller binding. Analog-only trigger use (whammy bars)
 * sets no button bit and keeps its own value. */
static void full_pressure(pad_state *st)
{
    if (st->buttons & PAD_L2) st->l2 = 255;
    if (st->buttons & PAD_R2) st->r2 = 255;
}

static int raphnet_parse(void *ctx, const uint8_t *rep, int len, pad_state *st)
{
    raphnet_ctx *c = ctx;
    const unsigned char *r = rep;
    unsigned b;
    int id = r[0], off = 1;

    if (c->layout == LAYOUT_LEGACY) {
        if (len < 8) return PARSE_NONE;
        pad_state_reset(st);
        parse_legacy(r, st);
        full_pressure(st);
        return PARSE_OK;
    }
    /* The adapters with report ids: id 1 is the gamepad report (62 bytes,
     * or 63 with the id). */
    if (len < 15) return PARSE_NONE;
    if (id != 0x01) return PARSE_NONE;

    pad_state_reset(st);
    b = (unsigned)r[off + 12] | (unsigned)r[off + 13] << 8;
    st->lx = axis8((unsigned)r[off + 0] | (unsigned)r[off + 1] << 8);
    st->ly = axis8((unsigned)r[off + 2] | (unsigned)r[off + 3] << 8);
    if (c->layout == LAYOUT_V2_GUITAR) {
        /* The guitar has no right stick: the firmware zeroes the
         * unused axes, so reading them as sticks would pin the
         * right stick to the top of the screen (and the touchbar is
         * a bar, not an axis). Centred, and both are triggers with
         * their own rest values. */
        st->rx = 128;
        st->ry = 128;
    } else {
        st->rx = axis8((unsigned)r[off + 4] | (unsigned)r[off + 5] << 8);
        st->ry = axis8((unsigned)r[off + 6] | (unsigned)r[off + 7] << 8);
    }

    /* The parse_* helpers index the full report (id byte at r[0]), the
     * same way the notes' "report +N" offsets are written. */
    switch (c->layout) {
    case LAYOUT_V2_GUITAR:
        parse_guitar(r, st);
        break;
    case LAYOUT_V2_DRUM:
        parse_drums(r, st);
        break;
    case LAYOUT_V2_TURNTABLE:
        parse_turntable(r, st);
        break;
    case LAYOUT_V2_NUNCHUK:
        parse_nunchuk(r, st);
        break;
    case LAYOUT_V3_GC:
        parse_gc(r, st);
        break;
    case LAYOUT_V3_N64:
        parse_n64(r, st);
        break;
    case LAYOUT_PSX:
        /* Fixed native Controller binding. Profiles remap this state for
         * guitars, dance pads, and specific games; no hidden mode switch. */
        st->buttons = psx_bits(b);
        break;
    case LAYOUT_V2_CLASSIC:
    default:
        st->buttons = classic_bits(b);
        break;
    }
    full_pressure(st);                  /* every layout */
    return PARSE_OK;
}

/* The legacy v1.x layout has no probe; pick it by product id. The others
 * start on the classic layout and are corrected by the probe. */
static void raphnet_setup(void *ctx0, uint16_t vid, uint16_t pid)
{
    raphnet_ctx *c = ctx0;

    (void)vid;
    memset(c, 0, sizeof *c);
    switch (pid) {
    case 0x0010: case 0x0012: case 0x0014:
        c->layout = LAYOUT_LEGACY;
        break;
    case 0x0044: case 0x0045: case 0x0046: case 0x0047:
        c->layout = LAYOUT_PSX;
        break;
    case 0x0020: case 0x0030: case 0x0033: case 0x0036:
    case 0x0039: case 0x003C: case 0x0061: case 0x0064:
    case 0x0091: case 0x0094:
        c->layout = LAYOUT_V3_N64;
        break;
    default:
        c->layout = raphnet_is_gcn64(pid) ? LAYOUT_V3_GC : LAYOUT_V2_CLASSIC;
        break;
    }
}

int raphnet_apply_decoder(void *ctx0, uint16_t pid, int probe_type, int decoder)
{
    raphnet_ctx *c = ctx0;

    if (!c) return 0;
    /* Always start from the PID default. This is also the reset path when a
     * user changes from a saved DDR family back to a guitar/generic profile. */
    raphnet_setup(ctx0, RAPHNET_VID, pid);
    if (decoder == RAPHNET_DECODER_GAMECUBE &&
        (raphnet_is_v2(pid) || raphnet_is_gcn64(pid))) {
        c->layout = LAYOUT_V3_GC;
        c->type = RAPHNET_CTL_GAMECUBE;
        return 1;
    }
    if (probe_type > 0) raphnet_set_type(ctx0, probe_type);
    return 0;
}

const pad_profile raphnet_profile = {
    "Raphnet adapter",
    k_ids, (int)(sizeof k_ids / sizeof k_ids[0]),
    raphnet_parse,
    NULL,                       /* no rumble we can reach */
    NULL,
    0, 0,
    raphnet_setup,
};
