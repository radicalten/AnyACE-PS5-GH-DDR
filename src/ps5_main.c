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

/* AnyACE-PS5-GH-DDR -- GH and DDR controller support on the PlayStation 5.
 *
 * Pads from other consoles and brands connect to the console's own
 * Bluetooth chip, beside the DualSense, and appear to games as DualSense
 * controllers of the main user.
 *
 *   hci_usb.c   the Bluetooth chip, shared with the system's driver
 *   host.c      pairing, reconnection, L2CAP, SDP and HID (Classic)
 *   le.c        the same over Bluetooth LE
 *   profiles.c  each controller's reports
 *   ps5_vpad.c  the virtual DualSense each pad drives
 *   web.c       the menu: a page on port 8095
 *   (no console hotkey: a plain payload cannot read the DualSense; the menu opens from the media row)
 *
 * See README.md for the release scope; run target-console tests before publishing.
 *
 * Stability comes first. It only touches what it created: its own Bluetooth
 * links, its own virtual pads, its own files under /data/anypad. When
 * something it depends on fails, it says so (log, notification, the menu)
 * and stays out of the way instead of retrying forever.
 *
 * The menu is started first, before anything that can fail, so that it is
 * there to explain a failure. It is a web page: from a phone or a PC at the
 * address the start-up notification gives, or on the console itself by
 * holding a button combination on the DualSense (L2 + R2 + OPTIONS for 1.5
 * seconds unless /data/anypad/config.ini says otherwise).
 *
 * Stopping: the menu's button, or create /data/anypad/stop. It disconnects
 * its pads, removes its virtual pads, puts back the controller setting it
 * changed, and exits. It does the same by itself when the console starts
 * going to rest mode (read from SceSystemStateMgrInfo), so nothing of it is left half-way across a sleep.
 * Pairing: the menu's button, or create /data/anypad/pair.
 */
#include "hci_usb.h"
#include "host.h"
#include "lock.h"
#include "log.h"
#include "netinfo.h"
#include "ps5_power.h"
#include "ps5_ui.h"
#include "ps5_apps.h"
#include "raphnet.h"
#include "usb_pads.h"
#include "remap.h"
#include "ps5_sysinfo.h"
#include "ps5_vpad.h"
#include "util.h"
#include "version.h"
#include "web.h"

#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/time.h>

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define STATE_DIR    "/data/anypad"
#define LOG_PATH     STATE_DIR "/anypad.log"
#define DB_PATH      STATE_DIR "/pads.db"
#define LOCK_PATH    STATE_DIR "/anypad.lock"
#define CONFIG_PATH  STATE_DIR "/config.ini"
#define PAIR_FLAG    STATE_DIR "/pair"
#define STOP_FLAG    STATE_DIR "/stop"
#define NO_ICON_FLAG STATE_DIR "/no_icon"          /* do not put AnyACE in the media row */
#define RM_ICON_FLAG STATE_DIR "/remove_icon"      /* take it out, once */
#define PAIR_SECONDS 60

#define OPEN_TRIES      5       /* opening Bluetooth: 5 tries, 3 s apart */
#define RAISED_TRIES    2       /* ... the first two with raised credentials */

/* Findable in the binary: strings dist/AnyACE-PS5-GH-DDR-*.elf | grep anypad-version */
static const char g_version_tag[] __attribute__((used)) = "anypad-version " ANYPAD_VERSION;

static volatile sig_atomic_t g_stop;
static volatile int g_web_stop;         /* the menu's stop button */
static volatile int g_retry;            /* the menu's retry button */
static volatile int g_bt_state = WEB_BT_TRYING;
static char g_bt_reason[200];

static host_t *g_host;                  /* NULL until Bluetooth is up */
static web_t *g_web;
static int g_vpad_ok;                   /* virtual pads are possible */
static int g_bt_attempt;                /* Bluetooth tries made in this round */
static long g_bt_next;                  /* when the next one is due */
static int g_bt_plain_creds;            /* the chip answered only without raised credentials */

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

/* ---- virtual pads follow the controllers ---------------------------------- */

/* ---- settings: /data/anypad/settings.txt, one "key=value" per line -------
 *   auto_ps=0|1          press PS on a pad as soon as it connects
 *   bind_user=auto|<hex> which user the pads are given to (also written to
 *                        the bind_user file that ps5_vpad.c reads)
 *   ps2_sg_menu=0|1      temporary menu map on each PS2 SG connect (default 1)
 *   wii_lp_menu=0|1      temporary menu map on each Wii Les Paul connect (default 1)
 *   PS1/PS2 adapters always use native Controller wiring. Instrument and
 *   game-specific layouts are per-pad Remap profiles, not global settings. */
#define PS_HOLD_MS 700                  /* how long PS is held, from the menu or automatically */
#define SETTINGS_FILE STATE_DIR "/settings.txt"
#define BIND_USER_FILE STATE_DIR "/bind_user"
static struct {
    int auto_ps;
    char bind_user[20];
    int ps2_sg_menu;
    int wii_lp_menu;
} g_set = { 0, "auto", 1, 1 };
static void guitar_startup_settings_changed(int old_ps2_menu, int old_wii_menu);
static long g_auto_ps_due[VPAD_MAX_SLOTS];     /* PS to press once the slot is live, 0: none */
static long g_menu_ip_due;                     /* when the menu address is retried, 0: not pending */
static int g_menu_ip_tries;                    /* retries made so far */

static void settings_load(void)
{
    FILE *f = fopen(SETTINGS_FILE, "r");
    char line[64];

    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "auto_ps=", 8) == 0) g_set.auto_ps = line[8] == '1';
        else if (strncmp(line, "bind_user=", 10) == 0) snprintf(g_set.bind_user, sizeof g_set.bind_user, "%s", line + 10);
        else if (strncmp(line, "ps2_sg_menu=", 12) == 0 &&
                 (line[12] == '0' || line[12] == '1') && line[13] == '\0')
            g_set.ps2_sg_menu = line[12] - '0';
        else if (strncmp(line, "wii_lp_menu=", 12) == 0 &&
                 (line[12] == '0' || line[12] == '1') && line[13] == '\0')
            g_set.wii_lp_menu = line[12] - '0';
    }
    fclose(f);
    log_line("settings: auto_ps=%d bind_user=%s ps2_sg_menu=%d wii_lp_menu=%d",
             g_set.auto_ps, g_set.bind_user, g_set.ps2_sg_menu, g_set.wii_lp_menu);
}

static int settings_save(void)
{
    FILE *f = fopen(SETTINGS_FILE, "w");

    if (!f) return 0;
    fprintf(f, "auto_ps=%d\nbind_user=%s\nps2_sg_menu=%d\nwii_lp_menu=%d\n",
            g_set.auto_ps, g_set.bind_user, g_set.ps2_sg_menu, g_set.wii_lp_menu);
    fclose(f);
    /* The user choice lives where the virtual pad code already looks. */
    if (strcmp(g_set.bind_user, "auto") == 0) {
        unlink(BIND_USER_FILE);
    } else if ((f = fopen(BIND_USER_FILE, "w")) != NULL) {
        fprintf(f, "%s\n", g_set.bind_user);
        fclose(f);
    }
    return 1;
}

static int web_settings_get(char *json, size_t max)
{
    vpad_user users[4];
    int n = g_vpad_ok ? vpad_users(users, 4) : 0, i, k;
    size_t used = 0;

#define PUT(...) do { k = snprintf(json + used, max - used, __VA_ARGS__); \
                      if (k < 0 || (size_t)k >= max - used) return 0; used += (size_t)k; } while (0)
    PUT("{\"auto_ps\":%s,\"bind_user\":\"%s\",\"ps2_sg_menu\":%s,\"wii_lp_menu\":%s,\"users\":[",
        g_set.auto_ps ? "true" : "false", g_set.bind_user,
        g_set.ps2_sg_menu ? "true" : "false", g_set.wii_lp_menu ? "true" : "false");
    for (i = 0; i < n; i++) {
        char name[48];
        size_t a = 0, b;
        for (b = 0; users[i].name[b] && a + 1 < sizeof name; b++)      /* JSON-safe */
            if ((unsigned char)users[i].name[b] >= 0x20 && users[i].name[b] != '"' && users[i].name[b] != '\\')
                name[a++] = users[i].name[b];
        name[a] = '\0';
        PUT("%s{\"id\":\"%x\",\"name\":\"%s\",\"initial\":%s}", i ? "," : "", (unsigned)users[i].id, name,
            users[i].initial ? "true" : "false");
    }
    PUT("]}");
#undef PUT
    return 1;
}

static const char *settings_query_value(const char *query, const char *key, size_t *value_len)
{
    size_t key_len = strlen(key);
    const char *p = query;

    while (p && *p) {
        const char *end = strchr(p, '&');
        if (!end) end = p + strlen(p);
        if ((size_t)(end - p) > key_len && strncmp(p, key, key_len) == 0 &&
            p[key_len] == '=') {
            const char *value = p + key_len + 1;
            *value_len = (size_t)(end - value);
            return value;
        }
        if (!*end) break;
        p = end + 1;
    }
    return NULL;
}

static int settings_query_bool(const char *query, const char *key, int *value)
{
    size_t n;
    const char *p = settings_query_value(query, key, &n);

    if (!p) return 0;                  /* omitted: preserve the old setting */
    if (n != 1 || (*p != '0' && *p != '1')) return -1;
    *value = *p - '0';
    return 1;
}

static int web_settings_set(const char *query)
{
    char user_before[20], bind_user[20];
    const char *p;
    size_t n;
    int i, parsed;
    int old_auto_ps = g_set.auto_ps;
    int old_ps2_menu = g_set.ps2_sg_menu, old_wii_menu = g_set.wii_lp_menu;
    int auto_ps = old_auto_ps, ps2_menu = old_ps2_menu, wii_menu = old_wii_menu;

    snprintf(user_before, sizeof user_before, "%s", g_set.bind_user);
    snprintf(bind_user, sizeof bind_user, "%s", g_set.bind_user);
    /* Parse and validate everything before changing any live setting. */
    parsed = settings_query_bool(query, "auto_ps", &auto_ps);
    if (parsed < 0) return 0;
    parsed = settings_query_bool(query, "ps2_sg_menu", &ps2_menu);
    if (parsed < 0) return 0;
    parsed = settings_query_bool(query, "wii_lp_menu", &wii_menu);
    if (parsed < 0) return 0;
    p = settings_query_value(query, "bind_user", &n);
    if (p) {
        if (n == 0 || n >= sizeof bind_user) return 0;
        memcpy(bind_user, p, n);
        bind_user[n] = '\0';
        if (strcmp(bind_user, "auto") != 0) {
            char *end;
            strtoul(bind_user, &end, 16);
            if (*end) return 0;
        }
    }

    g_set.auto_ps = auto_ps;
    snprintf(g_set.bind_user, sizeof g_set.bind_user, "%s", bind_user);
    g_set.ps2_sg_menu = ps2_menu;
    g_set.wii_lp_menu = wii_menu;
    if (!settings_save()) {
        g_set.auto_ps = old_auto_ps;
        snprintf(g_set.bind_user, sizeof g_set.bind_user, "%s", user_before);
        g_set.ps2_sg_menu = old_ps2_menu;
        g_set.wii_lp_menu = old_wii_menu;
        return 0;
    }
    log_line("settings: auto_ps=%d bind_user=%s ps2_sg_menu=%d wii_lp_menu=%d (from the page)",
             g_set.auto_ps, g_set.bind_user, g_set.ps2_sg_menu, g_set.wii_lp_menu);
    if (old_ps2_menu != g_set.ps2_sg_menu || old_wii_menu != g_set.wii_lp_menu)
        guitar_startup_settings_changed(old_ps2_menu, old_wii_menu);
    if (strcmp(user_before, g_set.bind_user) != 0 && g_vpad_ok)
        for (i = 0; i < VPAD_MAX_SLOTS; i++) vpad_reassign(i);
    return 1;
}

/* Each slot's remapping, loaded for the pad's ids when it connects. */
#define REMAP_DIR STATE_DIR "/remap"
static struct {
    remap_t map;                 /* active output map (temporary menu or game) */
    remap_t saved_map;           /* loaded/saved game map; never replaced just by connecting */
    unsigned vid, pid;
    int used;
    char family[32];             /* saved web family; "" = automatic detection */
    int decoder;                 /* explicit RAPHNET_DECODER_*, independent of family */
    int startup_menu;            /* map is the temporary, non-persistent guitar menu */
    remap_guitar_family guitar_family; /* detected family used by the two settings */
    char probe_type[64];         /* announcement-time Raphnet name, "" if silent */
} g_remap[VPAD_MAX_SLOTS];

#define LAYOUT_FILE STATE_DIR "/layout"
/* Keep version 3 for the fixed-Controller change: bumping it would erase
 * every saved custom profile. Users can reapply a Remap profile instead. */
#define LAYOUT_NOW "3"

/* Saved settings and remaps from an older build can keep a PS1/PS2 SG out of the user picker. */
static void layout_upgrade(void)
{
    char have[16] = "";
    FILE *f = fopen(LAYOUT_FILE, "r");
    int n;

    if (f) {
        if (fgets(have, sizeof have, f)) have[strcspn(have, "\r\n")] = '\0';
        fclose(f);
    }
    if (strcmp(have, LAYOUT_NOW) == 0) return;
    unlink(SETTINGS_FILE);
    unlink(BIND_USER_FILE);
    n = remap_clear_all(REMAP_DIR);
    if ((f = fopen(LAYOUT_FILE, "w")) != NULL) {
        fprintf(f, "%s\n", LAYOUT_NOW);
        fclose(f);
    }
    log_line("layout %s: saved settings and %d saved remaps cleared", LAYOUT_NOW, n);
}

static int family_id_known(const char *family)
{
    static const char *const ids[] = {
        "ps2_sg", "wii_lp", "ps2_ddr", "wii_gc_ddr", "wii_drum", "generic",
    };
    size_t i;

    if (!family || !*family) return 1;
    for (i = 0; i < sizeof ids / sizeof ids[0]; i++)
        if (strcmp(family, ids[i]) == 0) return 1;
    return 0;
}

static int guitar_menu_enabled(remap_guitar_family family)
{
    if (family == REMAP_GUITAR_PS2_SG) return g_set.ps2_sg_menu;
    if (family == REMAP_GUITAR_WII_LP) return g_set.wii_lp_menu;
    return 0;
}

static void guitar_startup_activate(int slot)
{
    remap_guitar_family family = g_remap[slot].guitar_family;

    if (!guitar_menu_enabled(family)) return;
    if (remap_guitar_menu(&g_remap[slot].map, family)) {
        g_remap[slot].startup_menu = 1;
        log_line("slot %d: temporary %s menu mapping active; saved game remap preserved",
                 slot, family == REMAP_GUITAR_PS2_SG ? "PS2 SG" : "Wii Les Paul");
    }
}

static void guitar_startup_restore(int slot)
{
    g_remap[slot].map = g_remap[slot].saved_map;
    g_remap[slot].startup_menu = 0;
}

static void on_connect(void *ud, int slot, const pad_info *info)
{
    (void)ud;
    if (slot >= 0 && slot < VPAD_MAX_SLOTS) {
        int loaded;

        g_remap[slot].vid = info->vid;
        g_remap[slot].pid = info->pid;
        g_remap[slot].used = 1;
        g_remap[slot].startup_menu = 0;
        g_remap[slot].guitar_family = REMAP_GUITAR_NONE;
        g_remap[slot].probe_type[0] = '\0';
        if (info->type) snprintf(g_remap[slot].probe_type, sizeof g_remap[slot].probe_type,
                                 "%s", info->type);
        g_remap[slot].family[0] = '\0';
        if (remap_family_load(REMAP_DIR, info->vid, info->pid,
                              g_remap[slot].family, sizeof g_remap[slot].family) &&
            !family_id_known(g_remap[slot].family))
            g_remap[slot].family[0] = '\0';
        g_remap[slot].decoder = remap_decoder_load(REMAP_DIR, info->vid, info->pid);
        loaded = remap_load(&g_remap[slot].saved_map, REMAP_DIR, info->vid, info->pid);
        g_remap[slot].map = g_remap[slot].saved_map;
        g_remap[slot].guitar_family = remap_startup_guitar_family(
            g_remap[slot].family, g_remap[slot].probe_type, info->vid, info->pid);
        if (loaded)
            log_line("slot %d: saved game remapping loaded for %04x:%04x", slot, info->vid, info->pid);
        /* Select the temporary map before vpad_add(), so the first frame the
         * console sees can never carry a saved always-left/always-up hold. */
        guitar_startup_activate(slot);
    }
    if (vpad_add(slot)) {
        if (slot >= 0 && slot < VPAD_MAX_SLOTS && g_remap[slot].startup_menu)
            notify("AnyACE: %s connected in menu mode; choose a Remap game preset", info->profile);
        else
            notify("AnyACE: %s connected", info->profile);
    } else {
        notify("AnyACE: %s connected, but without a virtual pad (see the log)", info->profile);
    }
    if (g_set.auto_ps && slot >= 0 && slot < VPAD_MAX_SLOTS) g_auto_ps_due[slot] = now_ms() + 15000;
}

/* The automatic PS press, once the slot's virtual pad is live. */
static void auto_ps_tick(long now)
{
    int i;

    for (i = 0; i < VPAD_MAX_SLOTS; i++) {
        if (!g_auto_ps_due[i]) continue;
        if (now > g_auto_ps_due[i]) { g_auto_ps_due[i] = 0; continue; }     /* never came up */
        if (!vpad_live(i)) continue;
        g_auto_ps_due[i] = 0;
        if (vpad_press_ps(i, PS_HOLD_MS)) log_line("slot %d: PS pressed automatically", i);
    }
}

static void on_state(void *ud, int slot, const pad_state *st)
{
    pad_state mapped = *st;

    (void)ud;
    if (slot >= 0 && slot < VPAD_MAX_SLOTS && g_remap[slot].used) remap_apply(&g_remap[slot].map, &mapped);
    vpad_update(slot, &mapped);
}

static void web_remap_apply(int slot, pad_state *st)
{
    if (slot >= 0 && slot < VPAD_MAX_SLOTS && g_remap[slot].used) remap_apply(&g_remap[slot].map, st);
}

static int web_remap_get(int slot, char *out, size_t max,
                         char *family, size_t family_max, int *decoder,
                         int *startup_menu)
{
    if (slot < 0 || slot >= VPAD_MAX_SLOTS || !g_remap[slot].used) return 0;
    if (family && family_max)
        snprintf(family, family_max, "%s", g_remap[slot].family);
    if (decoder) *decoder = g_remap[slot].decoder;
    if (startup_menu) *startup_menu = g_remap[slot].startup_menu;
    /* The editor must never mistake the temporary navigation map for the
     * user's saved game profile. The active map is still used by on_state()
     * and web_remap_apply(); this GET is specifically the saved configuration. */
    return remap_to_query(&g_remap[slot].saved_map, out, max);
}

/* Sets the slot's remapping, saves it for the pad's ids, and gives it to
 * every connected pad with the same ids. family == NULL and decoder == -1
 * preserve those settings for older API clients; empty/auto restores them.
 * explicit_safe_menu is accepted only for the canonical map and matching
 * family, so choosing the new persistent preset is intentional while a stale
 * page still cannot save the automatic temporary map over a game profile. */
static int web_remap_set(int slot, const char *query, const char *family, int decoder,
                         int explicit_safe_menu)
{
    remap_t r;
    char old_family[32];
    int i, active_decoder, old_decoder;

    if (slot < 0 || slot >= VPAD_MAX_SLOTS || !g_remap[slot].used) return 0;
    if (family && !family_id_known(family)) return 0;
    if (decoder < -1 || decoder > RAPHNET_DECODER_GAMECUBE) return 0;
    if (explicit_safe_menu != 0 && explicit_safe_menu != 1) return 0;
    if (!remap_from_query(&r, query)) return 0;
    if (!remap_guitar_menu_save_allowed(&r, family, g_remap[slot].startup_menu,
                                        explicit_safe_menu)) {
        if (explicit_safe_menu)
            log_line("slot %d: refused explicit safe-menu preset with mismatched map/family", slot);
        else
            log_line("slot %d: refused to save temporary guitar menu over the game remap", slot);
        return 0;
    }

    snprintf(old_family, sizeof old_family, "%s", g_remap[slot].family);
    old_decoder = g_remap[slot].decoder;
    /* Metadata goes first and the game map goes last. Every helper writes a
     * temporary file before renaming it, so a failure before the final map
     * save leaves the previous game map untouched. Roll back metadata too. */
    if (family && !remap_family_save(REMAP_DIR, g_remap[slot].vid,
                                     g_remap[slot].pid, family)) {
        log_line("slot %d: controller family could not be saved under %s", slot, REMAP_DIR);
        goto fail;
    }
    if (decoder >= 0 && !remap_decoder_save(REMAP_DIR, g_remap[slot].vid,
                                            g_remap[slot].pid, decoder)) {
        log_line("slot %d: report decoder could not be saved under %s", slot, REMAP_DIR);
        goto fail;
    }
    if (!remap_save(&r, REMAP_DIR, g_remap[slot].vid, g_remap[slot].pid)) {
        log_line("slot %d: remapping could not be saved under %s", slot, REMAP_DIR);
        goto fail;
    }
    active_decoder = decoder >= 0 ? decoder : old_decoder;
    for (i = 0; i < VPAD_MAX_SLOTS; i++) {
        if (!g_remap[i].used || g_remap[i].vid != g_remap[slot].vid ||
            g_remap[i].pid != g_remap[slot].pid) continue;
        /* Any explicit Save/Apply is the user's choice to leave temporary
         * menu mode. It becomes both the active map and the saved game map. */
        g_remap[i].saved_map = r;
        g_remap[i].map = r;
        g_remap[i].startup_menu = 0;
        if (family) {
            snprintf(g_remap[i].family, sizeof g_remap[i].family, "%s", family);
            g_remap[i].guitar_family = remap_startup_guitar_family(
                family, g_remap[i].probe_type, g_remap[i].vid, g_remap[i].pid);
        }
        if (family || decoder >= 0) {
            g_remap[i].decoder = active_decoder;
            /* Bluetooth pads have no wired decoder; usb_pads_set_family
             * simply returns 0 for them and for an already-unplugged slot. */
            usb_pads_set_family(i, g_remap[i].family, active_decoder);
        }
    }
    log_line("slot %d: remapping %s for %04x:%04x (family %s, decoder %s)", slot,
             remap_is_identity(&r) ? "cleared" : "saved",
             g_remap[slot].vid, g_remap[slot].pid,
             g_remap[slot].family[0] ? g_remap[slot].family : "auto",
             g_remap[slot].decoder == RAPHNET_DECODER_GAMECUBE ? "gc" : "auto");
    return 1;

fail:
    if (family) remap_family_save(REMAP_DIR, g_remap[slot].vid, g_remap[slot].pid, old_family);
    if (decoder >= 0) remap_decoder_save(REMAP_DIR, g_remap[slot].vid, g_remap[slot].pid, old_decoder);
    return 0;
}

static void guitar_startup_settings_changed(int old_ps2_menu, int old_wii_menu)
{
    int i;

    for (i = 0; i < VPAD_MAX_SLOTS; i++) {
        remap_guitar_family family;
        int changed;

        if (!g_remap[i].used) continue;
        family = g_remap[i].guitar_family;
        changed = (family == REMAP_GUITAR_PS2_SG && old_ps2_menu != g_set.ps2_sg_menu) ||
                  (family == REMAP_GUITAR_WII_LP && old_wii_menu != g_set.wii_lp_menu);
        if (!changed) continue;
        if (guitar_menu_enabled(family)) {
            guitar_startup_activate(i);
        } else {
            guitar_startup_restore(i);
            log_line("slot %d: saved game remap restored; temporary guitar menu disabled", i);
        }
    }
}

/* The menu's PS button: the same as holding PS on that pad. */
static int web_press_ps(int slot)
{
    return g_vpad_ok && vpad_press_ps(slot, PS_HOLD_MS);
}

static void on_disconnect(void *ud, int slot)
{
    (void)ud;
    if (slot >= 0 && slot < VPAD_MAX_SLOTS) {
        g_remap[slot].used = 0;
        g_remap[slot].startup_menu = 0;
        g_remap[slot].guitar_family = REMAP_GUITAR_NONE;
        g_remap[slot].probe_type[0] = '\0';
        g_remap[slot].family[0] = '\0';
        g_remap[slot].decoder = RAPHNET_DECODER_AUTO;
        g_auto_ps_due[slot] = 0;
    }
    vpad_remove(slot);
    notify("AnyACE: pad %d disconnected", slot + 1);
}

/* Wired Xbox pads take the slots after the Bluetooth ones. */
static const host_events k_usb_events = { on_connect, on_state, on_disconnect, NULL, NULL };
#define USB_FIRST_SLOT HOST_MAX_PADS
#define BT_CHIP_NODE "/dev/ugen0.2"

/* /data/anypad/gip_keepalive holds a number of seconds: re-send the wired
 * pads' wake-up sequence that often (for a pad that switches itself off).
 * Absent or 0: never, since the sequence costs a moment of input. */
#define GIP_KEEPALIVE_FILE STATE_DIR "/gip_keepalive"
static int gip_keepalive_seconds(void)
{
    FILE *f = fopen(GIP_KEEPALIVE_FILE, "r");
    int v = 0;

    if (!f) return 0;
    if (fscanf(f, "%d", &v) != 1 || v < 0 || v > 3600) v = 0;
    fclose(f);
    if (v) log_line("usb pads: keepalive every %d s (%s)", v, GIP_KEEPALIVE_FILE);
    return v;
}

/* The menu's rumble test: both motors on for a moment, then off. Games'
 * own rumble does not reach a virtual pad yet (the console offers no way to
 * read it back), so this is the only rumble there is for now. */
#define RUMBLE_TEST_MS 600
static long g_rumble_off[VPAD_MAX_SLOTS];

static int set_rumble(int slot, uint8_t strong, uint8_t weak)
{
    pad_output o;

    if (slot < HOST_MAX_PADS) return g_host && host_rumble(g_host, slot, strong, weak);
    memset(&o, 0, sizeof o);
    o.strong = strong;
    o.weak = weak;
    return usb_pads_set_output(slot, &o);
}

static int web_rumble(int slot)
{
    if (slot < 0 || slot >= VPAD_MAX_SLOTS || !set_rumble(slot, 255, 255)) return 0;
    g_rumble_off[slot] = now_ms() + RUMBLE_TEST_MS;
    log_line("slot %d: rumble test", slot);
    return 1;
}

static void rumble_tick(long now)
{
    int i;

    for (i = 0; i < VPAD_MAX_SLOTS; i++)
        if (g_rumble_off[i] && now >= g_rumble_off[i]) {
            g_rumble_off[i] = 0;
            set_rumble(i, 0, 0);
        }
}

static int web_probe(int slot)
{
    return g_vpad_ok && vpad_probe_start(slot, 90);
}

static const char *web_probe_status(int slot)
{
    return g_vpad_ok ? vpad_probe_status(slot) : "";
}

static int web_rebind(int slot)
{
    return g_vpad_ok ? vpad_rebind(slot) : 0;
}

static int web_make_p1(int slot, int allow_evict, char *msg, size_t max)
{
    int r;

    if (!g_vpad_ok) {
        if (msg && max) snprintf(msg, max, "Virtual pads unavailable");
        return 0;
    }
    r = vpad_make_p1(slot, allow_evict, msg, max);
    if (r == VPAD_P1_OK && msg && msg[0]) notify("AnyACE: %s", msg);
    return r;
}

static int web_restore_p1(char *msg, size_t max)
{
    int r;

    if (!g_vpad_ok) return 0;
    r = vpad_restore_p1(msg, max);
    if (r && msg && msg[0]) notify("AnyACE: %s", msg);
    return r;
}

static int web_p1_slot(void)
{
    return g_vpad_ok ? vpad_p1_slot() : -1;
}

static int web_slot_is_p1(int slot)
{
    return g_vpad_ok ? vpad_slot_is_p1(slot) : 0;
}

static const char *web_vpad_state(int slot)
{
    return g_vpad_ok ? vpad_status(slot) : "virtual pads unavailable";
}

static int web_wired_get(int i, web_wired *out)
{
    static const char *const names[] = { "", "starting", "live", "silent" };
    wired_pad_info info;

    if (!usb_pads_get(i, &info, &out->st)) return 0;
    snprintf(out->node, sizeof out->node, "%s", info.node);
    out->vid = info.vid;
    out->pid = info.pid;
    out->name = info.name;
    out->kind = info.kind;
    out->slot = info.slot;
    out->live = info.state == WIRED_ST_LIVE;
    out->state = names[info.state >= 0 && info.state <= 3 ? info.state : 0];
    out->reports = info.reports;
    out->type = info.type;
    return 1;
}

/* ---- Bluetooth, one try at a time ------------------------------------------ */

/* The host calls this whenever it waits for the chip, so the menu answers
 * even while a Bluetooth try is in progress (it used to freeze for ~5 s each
 * time, and the browser's pile-up of connections got "busy"). */
static void on_idle(void *ud)
{
    (void)ud;
    web_poll(g_web);
}

static void bt_begin(void)
{
    g_bt_attempt = 0;
    g_bt_next = 0;
    g_bt_reason[0] = '\0';
    g_bt_state = WEB_BT_TRYING;
    if (g_vpad_ok) vpad_creds_raise();
}

/* One try. The controller may answer only to a process that does not carry
 * raised credentials (not known), so the first
 * tries are made as they are and the rest with the original ones. Which
 * worked is logged. Virtual pads raise them again when they need to. */
static void bt_try(long now)
{
    host_events ev = { on_connect, on_state, on_disconnect, NULL, on_idle };
    hci_t hci;
    int attempt = ++g_bt_attempt;

    if (attempt == RAISED_TRIES + 1 && g_vpad_ok) {
        log_line("Bluetooth silent with raised credentials; trying with the original ones");
        if (vpad_creds_restore()) g_bt_plain_creds = 1;
    }
    if (hci_usb_open(&hci)) {
        g_host = host_open(hci, DB_PATH, &ev);
        if (g_host) {
            g_bt_state = WEB_BT_OK;
            log_line("Bluetooth ready after %d tr%s%s", attempt, attempt == 1 ? "y" : "ies",
                     g_bt_plain_creds ? ", answering only with the original credentials" : "");
            notify("AnyACE: Bluetooth ready (%d paired pads)", host_paired_count(g_host));
            return;
        }
        hci.ops->close(hci.ctx);
    }
    log_line("Bluetooth not ready (try %d of %d)", attempt, OPEN_TRIES);
    if (attempt >= OPEN_TRIES) {
        g_bt_state = WEB_BT_FAILED;
        snprintf(g_bt_reason, sizeof g_bt_reason,
                 "The Bluetooth chip does not answer (%d tries, with and without raised credentials). "
                 "Details in the log, 'diag' lines.", attempt);
        log_line("Bluetooth unavailable: %s", g_bt_reason);
        notify("AnyACE: Bluetooth does not answer.\nStill running: open the menu to see why");
        return;
    }
    g_bt_next = now + 3000;
}

static void bt_lost(const char *why)
{
    log_line("Bluetooth lost: %s", why);
    host_close(g_host);                 /* drops every pad and its virtual pad */
    g_host = NULL;
    g_bt_state = WEB_BT_FAILED;
    snprintf(g_bt_reason, sizeof g_bt_reason, "Bluetooth was lost (%s). Press Retry.", why);
    notify("AnyACE: Bluetooth was lost.\nPress Retry in the menu");
}

/* ---- flags ---------------------------------------------------------------- */

static void check_flags(long now)
{
    static long last_second;

    if (now / 1000 == last_second) return;
    last_second = now / 1000;
    if (access(STOP_FLAG, F_OK) == 0) {
        unlink(STOP_FLAG);
        g_stop = 1;
    }
    if (g_host && access(PAIR_FLAG, F_OK) == 0) {
        unlink(PAIR_FLAG);
        host_pair(g_host, PAIR_SECONDS);
        notify("AnyACE: searching for pads for %d s.\nPut your pad in pairing mode, then pick it in the AnyACE menu", PAIR_SECONDS);
    }
}

int main(void)
{
    web_cfg wc;
    char ip[16], url[64], menu_line[200];
    int have_ip, launcher_ok;
    const char *why = "stop requested";
    long last_power = 0;

    mkdir(STATE_DIR, 0755);
    log_open(LOG_PATH);
    log_line("AnyACE %s", ANYPAD_VERSION);
    layout_upgrade();
    settings_load();
    log_line("PS1/PS2 binding: controller (fixed); use Remap profiles for instrument layouts");
    (void)g_version_tag;

    if (!lock_take(LOCK_PATH)) {
        log_line("another instance is running");
        notify("AnyACE: already running");
        log_close();
        return 1;
    }
    unlink(STOP_FLAG);                  /* an old request is not for us */
    syscall(SYS_thr_set_name, -1, "anypad");    /* how others find us */
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    signal(SIGHUP, on_signal);
    signal(SIGPIPE, SIG_IGN);           /* a browser closing early */


    /* The menu first: it is what explains everything that follows. */
    memset(&wc, 0, sizeof wc);
    wc.host = &g_host;
    wc.stop = &g_web_stop;
    wc.retry = &g_retry;
    wc.bt_state = &g_bt_state;
    wc.bt_reason = g_bt_reason;
    wc.log_path = LOG_PATH;
    wc.version = ANYPAD_VERSION;
    wc.press_ps = web_press_ps;
    wc.wired = web_wired_get;
    wc.vpad_state = web_vpad_state;
    wc.rebind = web_rebind;
    wc.rumble = web_rumble;
    wc.probe = web_probe;
    wc.probe_status = web_probe_status;
    wc.settings_get = web_settings_get;
    wc.settings_set = web_settings_set;
    wc.remap_apply = web_remap_apply;
    wc.remap_get = web_remap_get;
    wc.remap_set = web_remap_set;
    wc.make_p1 = web_make_p1;
    wc.restore_p1 = web_restore_p1;
    wc.p1_slot = web_p1_slot;
    wc.slot_is_p1 = web_slot_is_p1;
    g_web = web_start(&wc, WEB_PORT);

    /* The entry in the media row that opens the menu in the browser. Done
     * before the start-up notification, so the message can say whether the
     * tile is there, and before the credentials are raised for the pads, as
     * Payload Manager does it with its own; /data/anypad/no_icon skips it,
     * remove_icon undoes it. -1: not attempted (the flags said no). */
    launcher_ok = -1;
    if (access(RM_ICON_FLAG, F_OK) == 0) {
        apps_remove_launcher();
        unlink(RM_ICON_FLAG);
        launcher_ok = 0;
    } else if (access(NO_ICON_FLAG, F_OK) != 0) {
        launcher_ok = apps_install_launcher();
    }

    /* The menu's address. Right after the jailbreak the network is often
     * still coming up; local_ip() then fails and the notification would
     * carry 127.0.0.1, which nothing but the console itself can reach —
     * the phone or PC gets a page that refuses to connect. Say the local
     * address for now and notify the network one from the main loop as
     * soon as the console has it. */
    have_ip = local_ip(ip);
    if (have_ip) snprintf(url, sizeof url, "http://%s:%d/", ip, WEB_PORT);
    else snprintf(url, sizeof url, "http://127.0.0.1:%d/", WEB_PORT);
    if (!have_ip && g_web) {
        g_menu_ip_due = now_ms() + 5000;
        g_menu_ip_tries = 0;
    }
    if (have_ip)
        snprintf(menu_line, sizeof menu_line, "Menu: %s%s", url,
                 launcher_ok == 0 ? " (or Media > AnyACE)" : " (open it in a browser)");
    else
        snprintf(menu_line, sizeof menu_line,
                 "Menu: %s (this console only%s); the network address follows shortly",
                 url, launcher_ok == 0 ? "; or Media > AnyACE" : "");
    if (g_web)
        notify("AnyACE %s\n%s\nFirst create a new user and give it the pad when the console asks. Play with your own user and tap PS to use that pad",
               ANYPAD_VERSION, menu_line);
    else
        notify("AnyACE %s\nCould not open the menu page (port %d in use?)",
               ANYPAD_VERSION, WEB_PORT);

    sysinfo_log();

    /* Without virtual pads there is nothing to connect controllers to:
     * Bluetooth is not touched at all, and the menu says why. */
    g_vpad_ok = vpad_init();
    if (!g_vpad_ok) {
        g_bt_state = WEB_BT_FAILED;
        snprintf(g_bt_reason, sizeof g_bt_reason,
                 "Virtual pads cannot be created on this system (see the log). Bluetooth was not touched.");
        notify("AnyACE: virtual pads cannot be created.\nSee the menu or the log. Bluetooth was not touched");
    } else {
        bt_begin();
        usb_pads_start(&k_usb_events, USB_FIRST_SLOT, BT_CHIP_NODE, STATE_DIR "/maps", REMAP_DIR,
                       gip_keepalive_seconds());
    }

    while (!g_stop && !g_web_stop) {
        long now;

        if (g_host) host_poll(g_host, 4);
        else usleep(4000);
        now = now_ms();
        web_poll(g_web);
        if (g_vpad_ok) {
            usb_pads_poll(now);
            vpad_poll(now);
            auto_ps_tick(now);
            rumble_tick(now);
        }

        /* The network address for the start-up notification, once the
         * console has one (see where g_menu_ip_due is first set). */
        if (g_menu_ip_due && now >= g_menu_ip_due) {
            if (local_ip(ip)) {
                g_menu_ip_due = 0;
                snprintf(url, sizeof url, "http://%s:%d/", ip, WEB_PORT);
                log_line("menu address: %s", url);
                notify("AnyACE menu:\n%s", url);
            } else if (++g_menu_ip_tries >= 60) {
                g_menu_ip_due = 0;
                log_line("menu: no network address after %d tries; open http://127.0.0.1:%d/ on the console itself",
                         g_menu_ip_tries, WEB_PORT);
            } else {
                g_menu_ip_due = now + 5000;
            }
        }

        /* Rest mode on its way: leave cleanly before it, not after. */
        if (now - last_power >= 200) {
            int ps = power_state();
            last_power = now;
            if (ps == POWER_GOING_TO_REST || ps == POWER_IN_REST) {
                why = "rest mode";
                notify("AnyACE: stopped by rest mode.\nLaunch it again after waking up");
                break;
            }
        }

        /* The Bluetooth: tries, loss, and the menu's retry button. */
        if (g_bt_state == WEB_BT_TRYING && now >= g_bt_next) bt_try(now);
        if (g_host && host_transport_lost(g_host)) bt_lost("no answer from the chip");
        if (g_retry) {
            g_retry = 0;
            if (g_vpad_ok && g_bt_state == WEB_BT_FAILED) {
                log_line("retrying Bluetooth at the user's request");
                bt_begin();
            } else {
                log_line("retry ignored (virtual pads not available, or not failed)");
            }
        }

        check_flags(now);
    }
    if (g_web_stop) why = "stop from the menu";
    else if (g_stop && strcmp(why, "stop requested") == 0) why = "stop requested (flag or signal)";

    log_line("stopping: %s", why);
    web_stop(g_web);
    if (g_vpad_ok && vpad_p1_slot() >= 0) {
        char dummy[128];
        vpad_restore_p1(dummy, sizeof dummy);
    }
    usb_pads_stop();                    /* the wired pads; removes their virtual pads */
    host_close(g_host);                 /* our links; removes our virtual pads */
    g_host = NULL;
    if (g_vpad_ok) {
        vpad_creds_restore();           /* leave the credentials as found */
    }
    lock_release();
    log_line("stopped");
    log_close();
    notify("AnyACE: stopped");
    return 0;
}
