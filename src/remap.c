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

#include "remap.h"
#include "raphnet.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

const char *const remap_names[REMAP_BUTTONS] = {
    "cross", "circle", "square", "triangle", "l1", "r1", "l2", "r2", "l3", "r3",
    "up", "down", "left", "right", "options", "create", "ps", "touchpad",
};

const uint32_t remap_bits[REMAP_BUTTONS] = {
    PAD_CROSS, PAD_CIRCLE, PAD_SQUARE, PAD_TRIANGLE, PAD_L1, PAD_R1, PAD_L2, PAD_R2, PAD_L3, PAD_R3,
    PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_OPTIONS, PAD_CREATE, PAD_PS, PAD_TOUCHPAD,
};

const char *const remap_whammy_names[WHAMMY_COUNT] = {
    "none", "r2_to_ly_up", "r2_to_rx", "ly_up_to_r2", "ly_up_to_rx", "r2_to_ry_up",
};

#define B_L2 6
#define B_R2 7

static int whammy_index(const char *name, size_t n)
{
    int i;

    for (i = 0; i < WHAMMY_COUNT; i++)
        if (strlen(remap_whammy_names[i]) == n && strncmp(name, remap_whammy_names[i], n) == 0)
            return i;
    return -1;
}

/* The four input axes, in order: left X, left Y, right X, right Y. */
static const char *const k_axis_name[REMAP_AXES] = { "lx", "ly", "rx", "ry" };

/* The input-axis values as four locals, in the same order. */
static uint8_t axis_value(const pad_state *st, int i)
{
    switch (i) {
    case 0: return st->lx;
    case 1: return st->ly;
    case 2: return st->rx;
    default: return st->ry;
    }
}

/* The four output axes, in the same order. */
static void set_output(pad_state *st, int i, uint8_t v)
{
    switch (i) {
    case 0: st->lx = v; break;
    case 1: st->ly = v; break;
    case 2: st->rx = v; break;
    default: st->ry = v; break;
    }
}

/* An axis target: 0..3 output axes, AXIS_NONE (4) nothing,
   AXIS_FIRST_BUTTON (5) + button index (0..17). */
static int axis_target_index(const char *name, size_t n)
{
    int i;

    if (n == 4 && strncmp(name, "none", 4) == 0) return AXIS_NONE;
    for (i = 0; i < 4; i++)
        if (strlen(k_axis_name[i]) == n && strncmp(name, k_axis_name[i], n) == 0) return i;
    for (i = 0; i < REMAP_BUTTONS; i++)
        if (strlen(remap_names[i]) == n && strncmp(name, remap_names[i], n) == 0) return AXIS_FIRST_BUTTON + i;
    return -1;
}

static const char *axis_target_name(int target, char *buf, size_t max)
{
    if (target >= 0 && target <= 3) return snprintf(buf, max, "%s", k_axis_name[target]), buf;
    if (target == AXIS_NONE) return snprintf(buf, max, "none"), buf;
    if (target >= AXIS_FIRST_BUTTON && target < AXIS_FIRST_BUTTON + REMAP_BUTTONS)
        return snprintf(buf, max, "%s", remap_names[target - AXIS_FIRST_BUTTON]), buf;
    return snprintf(buf, max, "none"), buf;
}

void remap_identity(remap_t *r)
{
    int i;

    memset(r, 0, sizeof *r);
    for (i = 0; i < REMAP_BUTTONS; i++) r->to[i] = (uint8_t)i;
    for (i = 0; i < REMAP_AXES; i++) r->axis[i] = (uint8_t)i;
}

int remap_is_identity(const remap_t *r)
{
    int i;

    for (i = 0; i < REMAP_BUTTONS; i++) if (r->to[i] != i) return 0;
    for (i = 0; i < REMAP_AXES; i++) if (r->axis[i] != i) return 0;
    return !r->swap_sticks && !r->always_left && !r->always_ry_up && !r->whammy
        && !r->invert_lx && !r->invert_ly && !r->invert_rx && !r->invert_ry;
}

/* The analogue value a source button contributes when it lands on a trigger. */
static uint8_t trigger_value(const pad_state *st, int from)
{
    if (from == B_L2) return st->l2;
    if (from == B_R2) return st->r2;
    return st->buttons & remap_bits[from] ? 255 : 0;
}

void remap_apply(const remap_t *r, pad_state *st)
{
    uint32_t in = st->buttons, out = 0;
    uint8_t l2 = 0, r2 = 0, t;
    int i;
    pad_state before = *st;

    if (remap_is_identity(r)) return;

    /* Axes first: each input axis lands on its target, latest wins.
       An output axis nobody lands on stays at rest. */
    for (i = 0; i < REMAP_AXES; i++) {
        int target = r->axis[i];
        uint8_t v = axis_value(&before, i);

        if (target <= 3) {
            set_output(st, target, v);
        } else if (target >= AXIS_FIRST_BUTTON && target < AXIS_FIRST_BUTTON + REMAP_BUTTONS) {
            int btn = target - AXIS_FIRST_BUTTON;
            if (btn == B_L2) { if (v > l2) l2 = v; }
            else if (btn == B_R2) { if (v > r2) r2 = v; }
            else if (v > 128 + 16 || v < 128 - 16) out |= remap_bits[btn];
        }
    }
    for (i = 0; i < REMAP_AXES; i++) {
        int mapped = 0, j;
        for (j = 0; j < REMAP_AXES; j++)
            if (r->axis[j] <= 3 && r->axis[j] == i) mapped = 1;
        if (!mapped) set_output(st, i, 128);
    }

    /* Buttons as before (and their trigger analogue travel). */
    for (i = 0; i < REMAP_BUTTONS; i++) {
        int to = r->to[i];
        if (to >= REMAP_BUTTONS) continue;
        if (in & remap_bits[i]) out |= remap_bits[to];
        /* A trigger's analogue travel follows whatever lands on it. */
        if (to == B_L2 && (t = trigger_value(&before, i)) > l2) l2 = t;
        if (to == B_R2 && (t = trigger_value(&before, i)) > r2) r2 = t;
    }
    st->buttons = out;
    st->l2 = l2;
    st->r2 = r2;

    /* True-analog whammy routing reads from the raw pre-remap state so
     * suppressing a duplicate digital R2/L2 strum bit never silences the
     * whammy bar. */
    switch (r->whammy) {
    case WHAMMY_R2_TO_LY_UP: {
        int v = 128 - (int)(before.r2 / 2u);
        st->ly = (uint8_t)(v < 0 ? 0 : v);
        break;
    }
    case WHAMMY_R2_TO_RX_POS: {
        int v = 128 + (int)(before.r2 / 2u);
        st->rx = (uint8_t)(v > 255 ? 255 : v);
        break;
    }
    case WHAMMY_LY_UP_TO_R2: {
        int w = (128 - (int)before.ly) * 2;
        uint8_t r2w = w > 0 ? (w > 255 ? 255 : (uint8_t)w) : 0;
        if (r2w > st->r2) st->r2 = r2w;
        st->ly = 128;
        break;
    }
    case WHAMMY_LY_UP_TO_RX_POS: {
        int d = 128 - (int)before.ly;
        int v = d > 0 ? 128 + d : 128;
        st->rx = (uint8_t)(v > 255 ? 255 : v);
        st->ly = 128;
        break;
    }
    case WHAMMY_R2_TO_RY_UP: {
        int v = 128 - (int)(before.r2 / 2u);
        st->ry = (uint8_t)(v < 0 ? 0 : v);
        break;
    }
    default:
        break;
    }

    if (r->swap_sticks) {
        t = st->lx; st->lx = st->rx; st->rx = t;
        t = st->ly; st->ly = st->ry; st->ry = t;
    }
    if (r->invert_lx) st->lx = (uint8_t)(255 - st->lx);
    if (r->invert_ly) st->ly = (uint8_t)(255 - st->ly);
    if (r->invert_rx) st->rx = (uint8_t)(255 - st->rx);
    if (r->invert_ry) st->ry = (uint8_t)(255 - st->ry);

    /* Constant guitar-identification holds:
     *   - always_left: PS2 Guitar Hero games identify a guitar by a constant
     *     Left d-pad press (hardwired on real PS2 SG guitars).
     *   - always_ry_up: Wii Guitar Hero games expect the right stick held up
     *     constantly (ry = 0). */
    if (r->always_left) st->buttons |= PAD_LEFT;
    if (r->always_ry_up) st->ry = 0;
}

static int button_index(const char *name, size_t n)
{
    int i;

    if (n == 4 && strncmp(name, "none", 4) == 0) return REMAP_NONE;
    for (i = 0; i < REMAP_BUTTONS; i++)
        if (strlen(remap_names[i]) == n && strncmp(name, remap_names[i], n) == 0) return i;
    return -1;
}

static void guitar_menu_button(remap_t *r, const char *from, const char *to)
{
    int f = button_index(from, strlen(from));
    int t = button_index(to, strlen(to));

    if (f >= 0 && t >= 0) r->to[f] = (uint8_t)t;
}

remap_guitar_family remap_startup_guitar_family(const char *saved_family,
                                                const char *probe_type,
                                                unsigned vid, unsigned pid)
{
    static const char *const non_guitar_probes[] = {
        "Wii drum kit", "Wii turntable", "Classic Controller",
        "Classic Controller Pro", "Nunchuk", "N64 controller",
        "GameCube pad / DDR mat", "PSX neGcon",
    };
    size_t i;

    if (vid != RAPHNET_VID) return REMAP_GUITAR_NONE;
    /* An explicit family is more reliable than an ambiguous or silent probe. */
    if (saved_family && *saved_family) {
        if (strcmp(saved_family, "ps2_sg") == 0) return REMAP_GUITAR_PS2_SG;
        if (strcmp(saved_family, "wii_lp") == 0) return REMAP_GUITAR_WII_LP;
        return REMAP_GUITAR_NONE;
    }
    if (probe_type && *probe_type) {
        if (strcmp(probe_type, "Wii guitar") == 0) return REMAP_GUITAR_WII_LP;
        for (i = 0; i < sizeof non_guitar_probes / sizeof non_guitar_probes[0]; i++)
            if (strcmp(probe_type, non_guitar_probes[i]) == 0) return REMAP_GUITAR_NONE;
        /* PSX reports do not distinguish an SG guitar from another Controller-
         * wired device. Match the web page's existing PSX fallback below. */
        if (strncmp(probe_type, "PSX ", 4) == 0)
            return raphnet_is_psx((uint16_t)pid) ? REMAP_GUITAR_PS2_SG : REMAP_GUITAR_NONE;
    }
    /* Silent and otherwise ambiguous probes use the same PID defaults as
     * detectControllerFamily() in the page. A saved family above always wins. */
    if (raphnet_is_psx((uint16_t)pid)) return REMAP_GUITAR_PS2_SG;
    if (raphnet_is_v2((uint16_t)pid)) return REMAP_GUITAR_WII_LP;
    return REMAP_GUITAR_NONE;
}

/* Build a versioned safe map. The current fret layout is Green=Cross/Accept,
 * Red=Circle/Reject, Yellow=Triangle, Blue=Left, and Orange=Right. Older
 * layouts are retained only for the stale-request save guard; they are never
 * installed as the current map. */
typedef enum {
    GUITAR_MENU_FRETS_BLUE_ACCEPT = 0,  /* Previous Blue=Cross, Orange=Circle layout. */
    GUITAR_MENU_FRETS_GREEN_ACCEPT = 1  /* Current requested fret layout. */
} guitar_menu_fret_layout;

static int guitar_menu_map(remap_t *r, remap_guitar_family family,
                           int include_ps_select, int analog_stick,
                           guitar_menu_fret_layout fret_layout)
{
    int i;

    if (!r || (family != REMAP_GUITAR_PS2_SG && family != REMAP_GUITAR_WII_LP)) return 0;
    remap_identity(r);
    /* Start fully neutral so unused tilt, trigger buttons, hardwired SG Left,
     * and unused analog/whammy axes cannot move a menu cursor or activate an
     * unrelated console control. Frets, Select/Minus/PB, and the Wii stick are
     * the intentional exceptions below. */
    for (i = 0; i < REMAP_BUTTONS; i++) r->to[i] = REMAP_NONE;
    for (i = 0; i < REMAP_AXES; i++) r->axis[i] = AXIS_NONE;

    if (family == REMAP_GUITAR_PS2_SG) {
        /* Native SG wires: Green=R2, Red=Circle, Yellow=Triangle, Blue=Cross,
         * Orange=Square, Strum=Up/Down, Start=Options, Select=touchpad.
         * Hardwired Left stays REMAP_NONE. Select is sent as PS when enabled. */
        guitar_menu_button(r, "up", "up");
        guitar_menu_button(r, "down", "down");
        guitar_menu_button(r, "options", "options");
        if (fret_layout == GUITAR_MENU_FRETS_GREEN_ACCEPT) {
            guitar_menu_button(r, "r2", "cross");     /* Green / Accept */
            guitar_menu_button(r, "circle", "circle");/* Red / Reject */
            guitar_menu_button(r, "triangle", "triangle"); /* Yellow */
            guitar_menu_button(r, "cross", "left");   /* Blue / Left */
            guitar_menu_button(r, "square", "right"); /* Orange / Right */
        } else {
            guitar_menu_button(r, "r2", "left");
            guitar_menu_button(r, "circle", "right");
            guitar_menu_button(r, "cross", "cross");
            guitar_menu_button(r, "square", "circle");
        }
        if (include_ps_select) guitar_menu_button(r, "touchpad", "ps");
    } else {
        /* Measured Wii wires: Green=Square, Red=Cross, Yellow=Create,
         * Blue=Options, Orange=Circle, Strum Up=L2, Strum Down=Triangle,
         * Plus=L1, Minus=R1, dedicated PB=R3. R2 remains neutral because it
         * is the analog whammy path. Known Classic Controller probes are
         * excluded from guitar startup selection; this Create mapping is only
         * for the Wii LP safe map, not the parser or original game presets. */
        guitar_menu_button(r, "l2", "up");
        guitar_menu_button(r, "triangle", "down");
        guitar_menu_button(r, "l1", "options");
        if (fret_layout == GUITAR_MENU_FRETS_GREEN_ACCEPT) {
            guitar_menu_button(r, "square", "cross");   /* Green / Accept */
            guitar_menu_button(r, "cross", "circle");   /* Red / Reject */
            guitar_menu_button(r, "create", "triangle");/* Yellow */
            guitar_menu_button(r, "options", "left");   /* Blue / Left */
            guitar_menu_button(r, "circle", "right");   /* Orange / Right */
        } else {
            guitar_menu_button(r, "square", "left");
            guitar_menu_button(r, "cross", "right");
            guitar_menu_button(r, "options", "cross");
            guitar_menu_button(r, "circle", "circle");
        }
        if (include_ps_select) {
            guitar_menu_button(r, "r1", "ps");
            guitar_menu_button(r, "r3", "ps");
        }
        /* Analog menu navigation, not D-pad emulation: the dedicated Wii
         * parser reports stick X/Y as lx/ly with 128 at rest. Keep that
         * analog travel and center the unused right-stick axes. */
        if (analog_stick) {
            r->axis[0] = 0;
            r->axis[1] = 1;
        }
    }
    return 1;
}

int remap_guitar_menu(remap_t *r, remap_guitar_family family)
{
    return guitar_menu_map(r, family, 1, 1, GUITAR_MENU_FRETS_GREEN_ACCEPT);
}

static int guitar_menu_variant_equal(const remap_t *r, remap_guitar_family family,
                                     int include_ps_select, int analog_stick,
                                     guitar_menu_fret_layout fret_layout)
{
    remap_t menu;
    char want[512], got[512];

    if (!r || !guitar_menu_map(&menu, family, include_ps_select, analog_stick,
                               fret_layout)) return 0;
    return remap_to_query(&menu, want, sizeof want) &&
           remap_to_query(r, got, sizeof got) && strcmp(want, got) == 0;
}

int remap_guitar_menu_equal(const remap_t *r, remap_guitar_family family)
{
    return guitar_menu_variant_equal(r, family, 1, 1, GUITAR_MENU_FRETS_GREEN_ACCEPT);
}

int remap_guitar_menu_save_allowed(const remap_t *r, const char *family,
                                   int startup_menu, int explicit_safe_menu)
{
    int ps2_menu = remap_guitar_menu_equal(r, REMAP_GUITAR_PS2_SG);
    int wii_menu = remap_guitar_menu_equal(r, REMAP_GUITAR_WII_LP);
    /* The immediately previous release used the old fret layout with PS.
     * Still older releases omitted Select/Minus -> PS; Wii also had an
     * all-neutral-axis version before analog navigation. */
    int previous_ps2_menu = guitar_menu_variant_equal(
        r, REMAP_GUITAR_PS2_SG, 1, 0, GUITAR_MENU_FRETS_BLUE_ACCEPT);
    int previous_wii_menu = guitar_menu_variant_equal(
        r, REMAP_GUITAR_WII_LP, 1, 1, GUITAR_MENU_FRETS_BLUE_ACCEPT);
    int legacy_ps2_menu = guitar_menu_variant_equal(
        r, REMAP_GUITAR_PS2_SG, 0, 0, GUITAR_MENU_FRETS_BLUE_ACCEPT);
    int legacy_wii_neutral = guitar_menu_variant_equal(
        r, REMAP_GUITAR_WII_LP, 0, 0, GUITAR_MENU_FRETS_BLUE_ACCEPT);
    int legacy_wii_analog = guitar_menu_variant_equal(
        r, REMAP_GUITAR_WII_LP, 0, 1, GUITAR_MENU_FRETS_BLUE_ACCEPT);

    if (explicit_safe_menu) {
        if (!family) return 0;
        return (ps2_menu && strcmp(family, "ps2_sg") == 0) ||
               (wii_menu && strcmp(family, "wii_lp") == 0);
    }
    /* Ordinary game/custom maps remain saveable. During automatic startup,
     * reject the current maps and every superseded temporary variant. Explicit
     * intent above accepts only the new canonical map and matching family. */
    return !(startup_menu && (ps2_menu || wii_menu || previous_ps2_menu ||
                              previous_wii_menu || legacy_ps2_menu ||
                              legacy_wii_neutral || legacy_wii_analog));
}

static int axis_index(const char *name, size_t n)
{
    int i;

    for (i = 0; i < REMAP_AXES; i++)
        if (strlen(k_axis_name[i]) == n && strncmp(name, k_axis_name[i], n) == 0) return i;
    return -1;
}

static const char *trim(const char *s, const char *end, size_t *len)
{
    while (s < end && isspace((unsigned char)*s)) s++;
    while (end > s && isspace((unsigned char)end[-1])) end--;
    *len = (size_t)(end - s);
    return s;
}

int remap_parse(remap_t *r, const char *text)
{
    const char *p = text, *nl;
    int used = 0, written = 0;

    remap_identity(r);
    while (p && *p) {
        const char *eq, *k, *v;
        size_t kn, vn;
        nl = strchr(p, '\n');
        if (!nl) nl = p + strlen(p);
        eq = memchr(p, '=', (size_t)(nl - p));
        k = trim(p, eq ? eq : nl, &kn);
        if (kn && k[0] != '#') {
            written = 1;
            if (eq) {
                int from = button_index(k, kn), to;
                v = trim(eq + 1, nl, &vn);
                if (from >= 0 && from < REMAP_BUTTONS && (to = button_index(v, vn)) >= 0) {
                    r->to[from] = (uint8_t)to;
                    used = 1;
                } else if (vn == 1 && (v[0] == '0' || v[0] == '1')) {
                    int on = v[0] == '1';
                    if (kn == 11 && strncmp(k, "swap_sticks", 11) == 0) { r->swap_sticks = (uint8_t)on; used = 1; }
                    else if (kn == 11 && strncmp(k, "always_left", 11) == 0) { r->always_left = (uint8_t)on; used = 1; }
                    else if (kn == 12 && strncmp(k, "always_ry_up", 12) == 0) { r->always_ry_up = (uint8_t)on; used = 1; }
                    else if (kn == 9 && strncmp(k, "invert_lx", 9) == 0) { r->invert_lx = (uint8_t)on; used = 1; }
                    else if (kn == 9 && strncmp(k, "invert_ly", 9) == 0) { r->invert_ly = (uint8_t)on; used = 1; }
                    else if (kn == 9 && strncmp(k, "invert_rx", 9) == 0) { r->invert_rx = (uint8_t)on; used = 1; }
                    else if (kn == 9 && strncmp(k, "invert_ry", 9) == 0) { r->invert_ry = (uint8_t)on; used = 1; }
                } else if (kn == 6 && strncmp(k, "whammy", 6) == 0) {
                    int wi = whammy_index(v, vn);
                    if (wi >= 0) { r->whammy = (uint8_t)wi; used = 1; }
                } else {
                    int axis = -1;
                    if (kn >= 7 && strncmp(k, "axis_", 5) == 0) {
                        int ai = axis_index(k + 5, kn - 5);
                        if (ai >= 0) axis = ai;
                    }
                    if (axis >= 0) {
                        int target = axis_target_index(v, vn);
                        if (target >= 0) { r->axis[axis] = (uint8_t)target; used = 1; }
                    }
                }
            }
        }
        p = *nl ? nl + 1 : nl;
    }
    return used || !written;
}

int remap_format(const remap_t *r, char *out, size_t max)
{
    size_t n = 0;
    int i, k, axis, at;

#define PUT(...) do { \
        k = snprintf(out + n, max - n, __VA_ARGS__); \
        if (k < 0 || (size_t)k >= max - n) return 0; \
        n += (size_t)k; \
    } while (0)
    out[0] = '\0';
    char at_buf[32];
    for (i = 0; i < REMAP_BUTTONS; i++)
        if (r->to[i] != i) PUT("%s = %s\n", remap_names[i], r->to[i] < REMAP_BUTTONS ? remap_names[r->to[i]] : "none");
    for (axis = 0; axis < REMAP_AXES; axis++) {
        at = r->axis[axis];
        if (at != axis) PUT("axis_%s = %s\n", k_axis_name[axis], axis_target_name(at, at_buf, sizeof at_buf));
    }
    if (r->swap_sticks) PUT("swap_sticks = 1\n");
    if (r->always_left) PUT("always_left = 1\n");
    if (r->always_ry_up) PUT("always_ry_up = 1\n");
    if (r->whammy > 0 && r->whammy < WHAMMY_COUNT) PUT("whammy = %s\n", remap_whammy_names[r->whammy]);
    if (r->invert_lx) PUT("invert_lx = 1\n");
    if (r->invert_ly) PUT("invert_ly = 1\n");
    if (r->invert_rx) PUT("invert_rx = 1\n");
    if (r->invert_ry) PUT("invert_ry = 1\n");
#undef PUT
    return 1;
}

int remap_from_query(remap_t *r, const char *q)
{
    const char *p = q;

    remap_identity(r);
    while (*p) {
        const char *end = strchr(p, ';');
        size_t n = end ? (size_t)(end - p) : strlen(p);
        if (n >= 2 && strncmp(p, "m=", 2) == 0) {
            const char *s = p + 2, *stop = p + n;
            while (s < stop) {
                char *e1, *e2;
                long from = strtol(s, &e1, 10), to;
                if (e1 == s || *e1 != '.' || e1 >= stop) return 0;
                to = strtol(e1 + 1, &e2, 10);
                if (e2 == e1 + 1 || from < 0 || from >= REMAP_BUTTONS || to < 0 || to > REMAP_NONE) return 0;
                r->to[from] = (uint8_t)to;
                s = e2;
                if (s < stop) {
                    if (*s != ',') return 0;
                    s++;
                    if (s >= stop) return 0;        /* a trailing comma */
                }
            }
        } else if (n == 4 && (p[3] == '0' || p[3] == '1') && p[2] == '=' && strncmp(p, "al", 2) == 0) {
            r->always_left = (uint8_t)(p[3] == '1');
        } else if (n == 5 && (p[4] == '0' || p[4] == '1') && p[3] == '=' && strncmp(p, "aru", 3) == 0) {
            r->always_ry_up = (uint8_t)(p[4] == '1');
        } else if (n >= 3 && strncmp(p, "wh=", 3) == 0) {
            int wi = whammy_index(p + 3, n - 3);
            if (wi < 0) return 0;
            r->whammy = (uint8_t)wi;
        } else if (n == 4 && (p[3] == '0' || p[3] == '1') && p[2] == '=') {
            int on = p[3] == '1';
            if (strncmp(p, "sw", 2) == 0) r->swap_sticks = (uint8_t)on;
            else return 0;
        } else if (n == 5 && (p[4] == '0' || p[4] == '1') && p[3] == '=' && p[0] == 'i') {
            int on = p[4] == '1';
            if (p[1] == 'l' && p[2] == 'x') r->invert_lx = (uint8_t)on;
            else if (p[1] == 'l' && p[2] == 'y') r->invert_ly = (uint8_t)on;
            else if (p[1] == 'r' && p[2] == 'x') r->invert_rx = (uint8_t)on;
            else if (p[1] == 'r' && p[2] == 'y') r->invert_ry = (uint8_t)on;
            else return 0;
        } else if (n >= 3 && strncmp(p, "ax=", 3) == 0) {
            const char *s = p + 3, *stop = p + n;
            int i = 0, slots = 0;
            while (s < stop) {
                const char *comma = strchr(s, ',');
                size_t tl = comma ? (size_t)(comma - s) : (size_t)(stop - s);
                char tok[16];
                int target;
                if (i >= REMAP_AXES) return 0;
                if (tl == 0 || tl >= sizeof tok) return 0;
                memcpy(tok, s, tl);
                tok[tl] = '\0';
                target = axis_target_index(tok, tl);
                if (target < 0) return 0;
                r->axis[i++] = (uint8_t)target;
                slots++;
                if (comma) s = comma + 1;
                else break;
            }
            if (slots != REMAP_AXES) return 0;
        } else if (n != 0) {
            return 0;
        }
        p += n;
        if (*p == ';') p++;
    }
    return 1;
}

int remap_to_query(const remap_t *r, char *out, size_t max)
{
    size_t n = 0;
    int i, k, first = 1;
    char at_buf[32];

#define PUT(...) do { \
        k = snprintf(out + n, max - n, __VA_ARGS__); \
        if (k < 0 || (size_t)k >= max - n) return 0; \
        n += (size_t)k; \
    } while (0)
    out[0] = '\0';
    PUT("m=");
    for (i = 0; i < REMAP_BUTTONS; i++) {
        PUT("%s%d.%d", first ? "" : ",", i, r->to[i]);
        first = 0;
    }
    PUT(";sw=%d;al=%d;aru=%d;wh=%s;ilx=%d;ily=%d;irx=%d;iry=%d", r->swap_sticks, r->always_left,
        r->always_ry_up, r->whammy < WHAMMY_COUNT ? remap_whammy_names[r->whammy] : "none",
        r->invert_lx, r->invert_ly, r->invert_rx, r->invert_ry);
    PUT(";ax=");
    for (i = 0; i < REMAP_AXES; i++) {
        axis_target_name(r->axis[i], at_buf, sizeof at_buf);
        PUT("%s%s", i == 0 ? "" : ",", at_buf);
    }
#undef PUT
    return 1;
}

static void remap_path(char *out, size_t max, const char *dir, unsigned vid, unsigned pid)
{
    snprintf(out, max, "%s/%04x_%04x.remap", dir, vid & 0xFFFF, pid & 0xFFFF);
}

static void family_path(char *out, size_t max, const char *dir, unsigned vid, unsigned pid)
{
    snprintf(out, max, "%s/%04x_%04x.family", dir, vid & 0xFFFF, pid & 0xFFFF);
}

static void decoder_path(char *out, size_t max, const char *dir, unsigned vid, unsigned pid)
{
    snprintf(out, max, "%s/%04x_%04x.decoder", dir, vid & 0xFFFF, pid & 0xFFFF);
}

static int family_id_valid(const char *family)
{
    size_t i, n = family ? strlen(family) : 0;

    if (n == 0 || n >= 32) return 0;
    for (i = 0; i < n; i++)
        if (!((family[i] >= 'a' && family[i] <= 'z') ||
              (family[i] >= '0' && family[i] <= '9') || family[i] == '_')) return 0;
    return 1;
}

int remap_family_load(const char *dir, unsigned vid, unsigned pid,
                      char *family, size_t family_max)
{
    char path[320], text[64];
    FILE *f;

    if (!family || family_max == 0) return 0;
    family[0] = '\0';
    family_path(path, sizeof path, dir, vid, pid);
    if (!(f = fopen(path, "r"))) return 0;
    if (!fgets(text, sizeof text, f)) { fclose(f); return 0; }
    fclose(f);
    text[strcspn(text, "\r\n")] = '\0';
    if (!family_id_valid(text) || strlen(text) >= family_max) return 0;
    strcpy(family, text);
    return 1;
}

int remap_family_save(const char *dir, unsigned vid, unsigned pid,
                      const char *family)
{
    char path[320], tmp[330];
    FILE *f;

    family_path(path, sizeof path, dir, vid, pid);
    if (!family || !*family) {
        /* Automatic detection: no sidecar. Missing is already the desired
         * state; any other unlink failure must be reported to the caller. */
        return unlink(path) == 0 || errno == ENOENT;
    }
    if (!family_id_valid(family)) return 0;
    mkdir(dir, 0755);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    if (!(f = fopen(tmp, "w"))) return 0;
    {
        int ok = fprintf(f, "%s\n", family) >= 0;
        if (fclose(f) != 0) ok = 0;
        if (!ok) {
            unlink(tmp);
            return 0;
        }
    }
    if (rename(tmp, path) == 0) return 1;
    unlink(tmp);
    return 0;
}

int remap_decoder_load(const char *dir, unsigned vid, unsigned pid)
{
    char path[320], text[16];
    FILE *f;

    decoder_path(path, sizeof path, dir, vid, pid);
    if (!(f = fopen(path, "r"))) return RAPHNET_DECODER_AUTO;
    if (!fgets(text, sizeof text, f)) { fclose(f); return RAPHNET_DECODER_AUTO; }
    fclose(f);
    text[strcspn(text, "\r\n")] = '\0';
    return strcmp(text, "gc") == 0 ? RAPHNET_DECODER_GAMECUBE : RAPHNET_DECODER_AUTO;
}

int remap_decoder_save(const char *dir, unsigned vid, unsigned pid, int decoder)
{
    char path[320], tmp[330];
    FILE *f;
    int ok;

    if (decoder != RAPHNET_DECODER_AUTO && decoder != RAPHNET_DECODER_GAMECUBE) return 0;
    decoder_path(path, sizeof path, dir, vid, pid);
    if (decoder == RAPHNET_DECODER_AUTO) {
        return unlink(path) == 0 || errno == ENOENT;
    }
    mkdir(dir, 0755);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    if (!(f = fopen(tmp, "w"))) return 0;
    ok = fputs("gc\n", f) != EOF;
    if (fclose(f) != 0) ok = 0;
    if (!ok) {
        unlink(tmp);
        return 0;
    }
    if (rename(tmp, path) == 0) return 1;
    unlink(tmp);
    return 0;
}

int remap_load(remap_t *r, const char *dir, unsigned vid, unsigned pid)
{
    char path[320], text[2048];
    FILE *f;
    size_t n;

    remap_identity(r);
    remap_path(path, sizeof path, dir, vid, pid);
    if (!(f = fopen(path, "r"))) return 0;
    n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = '\0';
    return remap_parse(r, text);
}

int remap_save(const remap_t *r, const char *dir, unsigned vid, unsigned pid)
{
    char path[320], tmp[330], text[2048];
    FILE *f;
    int ok;

    remap_path(path, sizeof path, dir, vid, pid);
    if (remap_is_identity(r)) return unlink(path) == 0 || errno == ENOENT;
    if (!remap_format(r, text, sizeof text)) return 0;
    mkdir(dir, 0755);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    if (!(f = fopen(tmp, "w"))) return 0;
    ok = fputs(text, f) != EOF;
    if (fclose(f) != 0) ok = 0;
    if (!ok) {
        unlink(tmp);
        return 0;
    }
    if (rename(tmp, path) == 0) return 1;
    unlink(tmp);
    return 0;
}

int remap_clear_all(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    char path[320];
    size_t len;
    int n = 0;

    if (!d) return 0;
    while ((e = readdir(d)) != NULL) {
        len = strlen(e->d_name);
        if (!((len >= 6 && strcmp(e->d_name + len - 6, ".remap") == 0) ||
              (len >= 7 && strcmp(e->d_name + len - 7, ".family") == 0) ||
              (len >= 8 && strcmp(e->d_name + len - 8, ".decoder") == 0))) continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (unlink(path) == 0) n++;
    }
    closedir(d);
    return n;
}
