/*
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
 */

#include "usb_quirks.h"

#include <string.h>

static const struct { unsigned vid, pid; int model; const char *name; } k_models[] = {
    { 0x054C, 0x05C4, USBPAD_DS4, "DualShock 4 (USB)" },
    { 0x054C, 0x09CC, USBPAD_DS4, "DualShock 4 v2 (USB)" },
    { 0x054C, 0x0BA0, USBPAD_DS4, "DualShock 4 USB adapter" },
    { 0x054C, 0x0268, USBPAD_DS3, "DualShock 3 (USB)" },
    { 0x057E, 0x2009, USBPAD_SWITCH, "Switch Pro Controller (USB)" },
    { 0x057E, 0x2017, USBPAD_SWITCH, "NSO SNES controller (USB)" },
    { 0x057E, 0x2019, USBPAD_SWITCH, "NSO N64 controller (USB)" },
    { 0x057E, 0x201A, USBPAD_SWITCH, "NSO Mega Drive controller (USB)" },
    { 0x2DC8, 0x3012, USBPAD_SWITCH, "8BitDo adapter (Switch mode)" },

    /* Raphnet Technologies (VID 0x289B): parses in raphnet.c. The PID
     * decides the firmware family (raphnetadapter.c, gcn64tools). */
    { 0x289B, 0x0044, USBPAD_RAPHNET, "Raphnet PSX adapter" },
    { 0x289B, 0x0045, USBPAD_RAPHNET, "Raphnet PSX adapter (2-player)" },
    { 0x289B, 0x0046, USBPAD_RAPHNET, "Raphnet PSX adapter (3-player)" },
    { 0x289B, 0x0047, USBPAD_RAPHNET, "Raphnet PSX adapter (4-player)" },
    { 0x289B, 0x0028, USBPAD_RAPHNET, "Raphnet WUSBMote v2.0 (1-player)" },
    { 0x289B, 0x0029, USBPAD_RAPHNET, "Raphnet WUSBMote v2.0 (2-player)" },
    { 0x289B, 0x002A, USBPAD_RAPHNET, "Raphnet WUSBMote v2.0 (mouse)" },
    { 0x289B, 0x002B, USBPAD_RAPHNET, "Raphnet WUSBMote v2.1 (1-player)" },
    { 0x289B, 0x002C, USBPAD_RAPHNET, "Raphnet WUSBMote v2.1 (2-player)" },
    { 0x289B, 0x0080, USBPAD_RAPHNET, "Raphnet WUSBMote v2.2 (1-player)" },
    { 0x289B, 0x0081, USBPAD_RAPHNET, "Raphnet WUSBMote v2.2 (2-player)" },
    { 0x289B, 0x0082, USBPAD_RAPHNET, "Raphnet WUSBMote v2.2 (mouse)" },
    { 0x289B, 0x0083, USBPAD_RAPHNET, "Raphnet WUSBMote v2.2 (tablet)" },
    /* Legacy WUSBMote (V-USB firmware): fixed 8-byte reports, no config. */
    { 0x289B, 0x0010, USBPAD_RAPHNET, "Raphnet WUSBMote v1.2 (joystick)" },
    { 0x289B, 0x0014, USBPAD_RAPHNET, "Raphnet WUSBMote v1.3 (joystick)" },
    { 0x289B, 0x0012, USBPAD_RAPHNET, "Raphnet WUSBMote v1.2.1 (joystick)" },
    /* GC/N64 to USB v3.x (GameCube controllers, Wii/GC DDR dance pads, N64). */
    { 0x289B, 0x0017, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.0" },
    { 0x289B, 0x001D, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.2" },
    { 0x289B, 0x0020, USBPAD_RAPHNET, "Raphnet GC/N64 adapter (N64)" },
    { 0x289B, 0x0021, USBPAD_RAPHNET, "Raphnet GC/N64 adapter (GC)" },
    { 0x289B, 0x0022, USBPAD_RAPHNET, "Raphnet GC/N64 adapter (2-player)" },
    { 0x289B, 0x0030, USBPAD_RAPHNET, "Raphnet GC/N64 adapter (2P N64)" },
    { 0x289B, 0x0031, USBPAD_RAPHNET, "Raphnet GC/N64 adapter (2P GC)" },
    { 0x289B, 0x0032, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.4" },
    { 0x289B, 0x0033, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.4 (N64)" },
    { 0x289B, 0x0034, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.4 (GC)" },
    { 0x289B, 0x0035, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.4 (2P)" },
    { 0x289B, 0x0036, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.4 (2P N64)" },
    { 0x289B, 0x0037, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.4 (2P GC)" },
    { 0x289B, 0x0038, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.5" },
    { 0x289B, 0x0039, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.5 (N64)" },
    { 0x289B, 0x003A, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.5 (GC)" },
    { 0x289B, 0x003B, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.5 (2P)" },
    { 0x289B, 0x003C, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.5 (2P N64)" },
    { 0x289B, 0x003D, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.5 (2P GC)" },
    { 0x289B, 0x0060, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.6" },
    { 0x289B, 0x0061, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.6 (N64)" },
    { 0x289B, 0x0062, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.6 (GC)" },
    { 0x289B, 0x0063, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.6 (2P)" },
    { 0x289B, 0x0064, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.6 (2P N64)" },
    { 0x289B, 0x0065, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.6 (2P GC)" },
    { 0x289B, 0x0090, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.7" },
    { 0x289B, 0x0091, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.7 (N64)" },
    { 0x289B, 0x0092, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.7 (GC)" },
    { 0x289B, 0x0093, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.7 (2P)" },
    { 0x289B, 0x0094, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.7 (2P N64)" },
    { 0x289B, 0x0095, USBPAD_RAPHNET, "Raphnet GC/N64 adapter v3.7 (2P GC)" },
};

int usb_quirks_model(unsigned vid, unsigned pid)
{
    size_t i;

    for (i = 0; i < sizeof k_models / sizeof k_models[0]; i++)
        if (k_models[i].vid == vid && k_models[i].pid == pid) return k_models[i].model;
    return USBPAD_HID;
}

const char *usb_quirks_name(unsigned vid, unsigned pid)
{
    size_t i;

    for (i = 0; i < sizeof k_models / sizeof k_models[0]; i++)
        if (k_models[i].vid == vid && k_models[i].pid == pid) return k_models[i].name;
    return "";
}

int usb_quirks_wake_control(int model, usb_ctl *ctl, uint8_t *data, int max)
{
    if (model == USBPAD_DS3 && max >= 4) {
        /* SET_REPORT of feature report 0xF4: "start sending input". */
        ctl->request_type = 0x21;       /* host to device, class, interface */
        ctl->request = 0x09;
        ctl->value = 0x03F4;            /* feature report, id 0xF4 */
        ctl->index = 0;
        data[0] = 0x42; data[1] = 0x0C; data[2] = 0x00; data[3] = 0x00;
        return 4;
    }
    return 0;
}

int usb_quirks_start_report(int model, int step, uint8_t *out, int max)
{
    if (model == USBPAD_SWITCH && max >= 2) {
        /* The USB handshake the Switch does: then the pad takes the same
         * subcommands as over Bluetooth, and sends the same reports. */
        switch (step) {
        case 0: out[0] = 0x80; out[1] = 0x02; return 2;       /* handshake */
        case 1: out[0] = 0x80; out[1] = 0x04; return 2;       /* USB only, no timeout */
        default: return 0;
        }
    }
    return 0;
}

int usb_quirks_output(int model, const pad_output *o, uint8_t *out, int max)
{
    if (model == USBPAD_DS4 && max >= 32) {
        /* Report 0x05: [1] flags (rumble and light bar valid) [4] weak
         * [5] strong [6..8] colour, the rest zero. */
        memset(out, 0, 32);
        out[0] = 0x05;
        out[1] = 0x07;
        out[4] = o->weak;
        out[5] = o->strong;
        out[6] = o->r;
        out[7] = o->g;
        out[8] = o->b;
        return 32;
    }
    return 0;
}
