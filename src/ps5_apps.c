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

#include "ps5_apps.h"
#include "launcher.h"
#include "log.h"

#include <dlfcn.h>
#include <stddef.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

extern const unsigned char icon_png_data[];
extern const unsigned int icon_png_data_len;

int sceAppInstUtilInitialize(void);
int sceAppInstUtilTerminate(void);
int sceAppInstUtilAppUnInstall(const char *title_id);

/* Looked up at run time: firmware 13.60 does not export it, and the loader
 * silently refuses to start a payload with an import it cannot resolve
 * (found by Nicolas8aa on ps5-wireless-pads, issue 3). Without it the
 * media-row tile is skipped; the rest works. */
typedef int (*install_title_dir_fn)(const char *title_id, const char *dir, void *reserved);

/* Firmware 13.xx no longer exports sceAppInstUtilAppInstallTitleDir at all,
 * so the lookup above finds nothing and the tile would never register.
 * sceAppInstUtilAppInstallAll is still there: it rescans /user/app and
 * registers every staged title directory in it, which is how ftpsrv,
 * Payload Manager and PatchDL (0.0.7, tested on 13.60) keep their tile on
 * those firmwares. Takes one options pointer; called with NULL. */
typedef int (*install_all_fn)(void *opts);

static const char *const k_appinst_libs[] = {
    "libSceAppInstUtil.sprx", "/system/common/lib/libSceAppInstUtil.sprx",
};

static void *open_appinst(void)
{
    size_t i;
    void *lib;

    lib = dlopen(k_appinst_libs[0], RTLD_NOW | RTLD_GLOBAL);
    for (i = 0; !lib && i < sizeof k_appinst_libs / sizeof k_appinst_libs[0]; i++) {
        lib = dlopen(k_appinst_libs[i], RTLD_NOW | RTLD_GLOBAL);
    }
    return lib;
}

static install_title_dir_fn find_install(void)
{
    install_title_dir_fn f =
        (install_title_dir_fn)dlsym(RTLD_DEFAULT, "sceAppInstUtilAppInstallTitleDir");
    void *lib;

    if (f) return f;
    lib = open_appinst();
    return lib ? (install_title_dir_fn)dlsym(lib, "sceAppInstUtilAppInstallTitleDir") : NULL;
}

static install_all_fn find_install_all(void)
{
    install_all_fn f = (install_all_fn)dlsym(RTLD_DEFAULT, "sceAppInstUtilAppInstallAll");
    void *lib;

    if (f) return f;
    lib = open_appinst();
    return lib ? (install_all_fn)dlsym(lib, "sceAppInstUtilAppInstallAll") : NULL;
}

/* Written into the tile's own directory only after the installer accepted
 * the title, so files left behind by a failed attempt are not mistaken for
 * an installed tile (the same trap PatchDL hit: without a receipt the next
 * run reported "already installed" and never retried). Living inside the
 * directory also means that deleting the tile from the Media row deletes
 * the receipt with it, and the next run installs it again. */
#define RECEIPT LAUNCHER_APP_ROOT "/" LAUNCHER_TITLE_ID "/.anyace_registered"

static int receipt_written(void)
{
    struct stat st;

    return stat(RECEIPT, &st) == 0;
}

static void receipt_write(void)
{
    FILE *f = fopen(RECEIPT, "wb");

    if (f) {
        fputs("1\n", f);
        fclose(f);
    }
}

static void receipt_clear(void)
{
    unlink(RECEIPT);
}

int apps_install_launcher(void)
{
    struct stat st;
    install_title_dir_fn install;
    install_all_fn install_all;
    int w, r;

    w = launcher_write(LAUNCHER_APP_ROOT, icon_png_data, icon_png_data_len);
    if (w < 0) {
        log_line("launcher: could not write the files under %s", LAUNCHER_APP_ROOT);
        return -1;
    }
    if (w > 0) receipt_clear();               /* the files are new; the old receipt proves nothing */
    if (w == 0 && receipt_written() &&
        stat(LAUNCHER_APP_ROOT "/" LAUNCHER_TITLE_ID "/sce_sys/icon0.png", &st) == 0) {
        log_line("launcher: already installed and up to date");
        return 0;
    }
    install = find_install();
    install_all = install ? NULL : find_install_all();
    if (!install && !install_all) {
        log_line("launcher: sceAppInstUtilAppInstallTitleDir and AppInstallAll are not on "
                 "this firmware; no media-row tile");
        return -1;
    }
    if ((r = sceAppInstUtilInitialize()) != 0) {
        log_line("launcher: sceAppInstUtilInitialize -> %#x", (unsigned)r);
        return -1;
    }
    if (install) {
        r = install(LAUNCHER_TITLE_ID, LAUNCHER_APP_ROOT "/", 0);
        log_line("launcher: installed %s in the media row -> %#x", LAUNCHER_TITLE_ID, (unsigned)r);
    } else {
        r = install_all(NULL);
        log_line("launcher: AppInstallTitleDir is not on this firmware; registered through "
                 "AppInstallAll -> %#x", (unsigned)r);
    }
    sceAppInstUtilTerminate();
    if (r == 0) receipt_write();
    return r == 0 ? 0 : -1;
}

int apps_remove_launcher(void)
{
    int r = sceAppInstUtilInitialize();

    if (r == 0) {
        r = sceAppInstUtilAppUnInstall(LAUNCHER_TITLE_ID);
        sceAppInstUtilTerminate();
    }
    log_line("launcher: removed %s -> %#x", LAUNCHER_TITLE_ID, (unsigned)r);
    receipt_clear();                          /* before launcher_remove_files: it rmdirs the folder */
    launcher_remove_files(LAUNCHER_APP_ROOT);
    return r == 0 ? 0 : -1;
}
