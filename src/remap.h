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

/* A per-pad remapping, applied to every pad_state after the profile has
 * parsed it and before the console sees it: each button the pad sends can
 * become any PlayStation button (or nothing), each stick axis can land on
 * another output axis, a trigger, a button or nothing, and the sticks can
 * be swapped and each axis inverted. Works the same for every profile and
 * for wired pads.
 *
 * Kept as text, one setting per line, in <dir>/VVVV_PPPP.remap (hex ids):
 *
 *   cross = circle          the pad's cross acts as circle
 *   l2 = none               the pad's L2 does nothing
 *   axis_lx = ly            the pad's left X acts as the left Y stick
 *   axis_ry = cross         the pad's right stick Y acts as cross (an X)
 *   swap_sticks = 1
 *   invert_ly = 1           left stick up/down reversed (also lx, rx, ry)
 *   always_left = 1         the output always presses Left d-pad, whatever
 *                           the pad sends (used for the Wii guitar, whose
 *                           right stick always reads "up" — the PS2 Guitar
 *                           Hero games identify a guitar by a constant
 *                           Left press, and the Wii guitar needs it forced)
 *
 * Axes with no line keep their meaning; axes that land on a trigger carry
 * their analogue value (like a real trigger); an axis that lands on a
 * plain button presses it while the axis is pushed past rest (moves more
 * than 16/128 from the centre). Buttons not mentioned keep their meaning.
 * The page sends the same thing in one line ("m=0.1,1.0;sw=1;ily=1;ax=lx,ly,rx,ry"),
 * indexes into remap_names, 0..3 an output axis, 4 "nothing", 5..18 the
 * buttons' indexes into remap_names, in line with the axis section.
 *
 * Internal target numbers (remap_t.axis[i]): 0..3 output axes (lx,ly,rx,ry),
 * AXIS_NONE (4) nothing, AXIS_FIRST_BUTTON (5) + button index (0..17).
 * An axis that lands on nothing is dropped. An output axis with no
 * mapping to it stays at rest (128). If several axes land on one output,
 * the latest wins. Swap and invert are applied after the axis remap. */
#ifndef ANYPAD_REMAP_H
#define ANYPAD_REMAP_H

#include "pad.h"

#include <stddef.h>
#include <stdint.h>

#define REMAP_BUTTONS 18
#define REMAP_NONE    REMAP_BUTTONS

#define REMAP_AXES    4
#define AXIS_NONE     4                 /* axis target: nothing */
#define AXIS_FIRST_BUTTON 5             /* axis target: button (target - AXIS_FIRST_BUTTON) */

/* True-analog whammy routing between unipolar R2 trigger (0..255, rest 0)
 * and stick axes (128 rest -> 0 up or 255 right). Lets a Wii Les Paul drive
 * PS2/PS3/X360 whammy and a PS2 SG drive Wii/Dolphin/PS3 whammy without
 * fighting digital button remaps or adding a resting offset. */
enum {
    WHAMMY_NONE = 0,
    WHAMMY_R2_TO_LY_UP,                 /* Wii R2 (0..255) -> Left Stick Y up (128..0) */
    WHAMMY_R2_TO_RX_POS,                /* Wii R2 (0..255) -> Right Stick X right (128..255) */
    WHAMMY_LY_UP_TO_R2,                 /* PS2 SG Left Stick Y up (128..0) -> R2 (0..255) */
    WHAMMY_LY_UP_TO_RX_POS,             /* PS2 SG Left Stick Y up (128..0) -> Right Stick X (128..255) */
    WHAMMY_R2_TO_RY_UP,                 /* Wii R2 (0..255) -> Right Stick Y up (128..0) */
    WHAMMY_COUNT,
};

extern const char *const remap_names[REMAP_BUTTONS];    /* "cross", "circle", ... */
extern const uint32_t remap_bits[REMAP_BUTTONS];        /* PAD_CROSS, PAD_CIRCLE, ... */
extern const char *const remap_whammy_names[WHAMMY_COUNT];

typedef struct {
    uint8_t to[REMAP_BUTTONS];      /* index of what each button becomes, or REMAP_NONE */
    uint8_t axis[REMAP_AXES];      /* target per input axis: 0..3 output axis, AXIS_NONE, or AXIS_FIRST_BUTTON + button index */
    uint8_t swap_sticks;
    uint8_t always_left;        /* force the output to carry Left d-pad (PS2 GH guitar ID) */
    uint8_t always_ry_up;       /* force Right Stick Y = 0 / always up (Wii GH guitar ID) */
    uint8_t whammy;             /* WHAMMY_* analog whammy routing */
    uint8_t invert_lx, invert_ly, invert_rx, invert_ry;
} remap_t;

/* Temporary guitar startup families. These are deliberately separate from
 * the web's saved family string: an ambiguous/silent probe may need the same
 * PID fallback as the page, while an explicit saved family always wins. */
typedef enum {
    REMAP_GUITAR_NONE = 0,
    REMAP_GUITAR_PS2_SG,
    REMAP_GUITAR_WII_LP
} remap_guitar_family;

/* Choose a guitar only for Raphnet adapters. Saved family metadata wins;
 * a positive Wii-guitar probe is next, known non-guitar probes are excluded,
 * and ambiguous/silent PSX/WUSBMote probes use the page's existing PID default. */
remap_guitar_family remap_startup_guitar_family(const char *saved_family,
                                                const char *probe_type,
                                                unsigned vid, unsigned pid);

/* Build the canonical safe-menu navigation map approved for both guitars:
 * Strum Up/Down -> Up/Down, Green -> Cross/Accept, Red -> Circle/Reject,
 * Yellow -> Triangle, Blue -> Left, Orange -> Right, Start/Plus -> Options,
 * and Select/Minus -> PS. Wii dedicated PB/Select (R3) also sends PS; whammy/R2
 * stays neutral. Automatic startup uses this same map temporarily; an explicitly
 * selected safe preset may intentionally persist it. Every other button and
 * unused axis/trigger is neutral. Wii LP stick X/Y intentionally passes through
 * as analog Left X/Y (centered at rest), without generating D-pad buttons; its
 * other axes stay neutral. Neither identification hold nor whammy routing is
 * enabled. Returns 0 for an unsupported family. */
int remap_guitar_menu(remap_t *r, remap_guitar_family family);

/* Compare a complete map with a canonical safe menu, including analog axes.
 * The save policy allows ordinary game/custom maps, rejects unintended current
 * or legacy temporary-menu saves during startup override (including the prior
 * PS-enabled fret layout, both older Wii axis variants, and the older PS2 map),
 * and permits a persistent safe menu only when explicit_safe_menu is set and
 * family matches the new canonical map (including its analog axes). */
int remap_guitar_menu_equal(const remap_t *r, remap_guitar_family family);
int remap_guitar_menu_save_allowed(const remap_t *r, const char *family,
                                   int startup_menu, int explicit_safe_menu);

void remap_identity(remap_t *r);
int  remap_is_identity(const remap_t *r);

/* Applies r to st in place. */
void remap_apply(const remap_t *r, pad_state *st);

/* The text form (above). Parsing takes what it understands and ignores the
 * rest; returns 0 only for text with nothing usable where something was
 * written. Formatting writes only what differs from the identity. */
int  remap_parse(remap_t *r, const char *text);
int  remap_format(const remap_t *r, char *out, size_t max);

/* The page's one-line form: "m=<from>.<to>,...;sw=1;ilx=1;ily=1;irx=1;iry=1;ax=<a>,<b>,<c>,<d>".
 * The axis names are "lx","ly","rx","ry","none" or a button name.
 * Returns 0 if anything in it is malformed. */
int  remap_from_query(remap_t *r, const char *q);
int  remap_to_query(const remap_t *r, char *out, size_t max);

/* <dir>/VVVV_PPPP.remap. Loading a missing file gives the identity and
 * returns 0; saving the identity removes the file. */
int  remap_load(remap_t *r, const char *dir, unsigned vid, unsigned pid);
int  remap_save(const remap_t *r, const char *dir, unsigned vid, unsigned pid);
int  remap_clear_all(const char *dir);

/* Optional controller-family metadata, saved beside (not inside) the remap.
 * It keeps the web selector honest for adapters whose probe is ambiguous.
 * Report decoding is separate explicit metadata below, never inferred from
 * this label. The one-line remap query and existing .remap files are unchanged.
 * family is a short ID such as "ps2_ddr" or "wii_gc_ddr"; an empty/NULL family
 * means automatic detection. Load returns 1 only for a valid saved ID. */
int  remap_family_load(const char *dir, unsigned vid, unsigned pid,
                       char *family, size_t family_max);
int  remap_family_save(const char *dir, unsigned vid, unsigned pid,
                       const char *family);

/* Separate explicit report-decoder metadata. Values are RAPHNET_DECODER_AUTO
 * (0) and RAPHNET_DECODER_GAMECUBE (1), defined in raphnet.h. It is set only
 * by an explicitly selected Wii/GC DDR preset, never inferred from a Classic
 * Controller or a family label alone. */
int  remap_decoder_load(const char *dir, unsigned vid, unsigned pid);
int  remap_decoder_save(const char *dir, unsigned vid, unsigned pid, int decoder);

#endif
