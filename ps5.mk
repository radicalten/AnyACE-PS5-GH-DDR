# AnyACE-PS5-GH-DDR
# AnyACE-PS5-GH-DDR modifications: Copyright (C) 2026 radicalten
# Original AnyACE-PS5 and AnyPad-PS5 authors retain their respective credits.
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

# The console payload, built with ps5-payload-sdk. Called from Makefile.

include $(PS5_PAYLOAD_SDK)/toolchain/prospero.mk

VERSION := $(shell sed -n 's/^\#define ANYPAD_VERSION "\(.*\)"/\1/p' src/version.h)
ELF   := dist/AnyACE-PS5-$(VERSION).elf
BUILD := build/ps5

CFLAGS  := -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -O2 -Isrc
LDLIBS  += -lScePad -lSceUserService -lSceSystemService -lSceAppInstUtil -ldl

SRCS := src/util.c src/log.c src/crc32.c src/smp_crypto.c src/profiles.c src/generic.c \
        src/host.c src/le.c src/raphnet.c \
        src/web.c src/web_page.c src/gip.c src/xinput.c src/usb_quirks.c src/usb_pads.c src/remap.c \
        src/config.c src/evstream.c src/hotkey.c src/lock.c src/netinfo.c src/usb_desc.c \
        src/hci_usb.c src/ps5_power.c src/ps5_ui.c src/ps5_apps.c src/ps5_sysinfo.c src/launcher.c src/icon_data.c src/ps5_vpad.c src/ps5_main.c
OBJS := $(patsubst src/%.c,$(BUILD)/%.o,$(SRCS))

$(ELF): $(OBJS)
	@mkdir -p dist
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(BUILD)/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<
