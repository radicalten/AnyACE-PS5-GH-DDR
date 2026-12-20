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

# Build and verify the AnyACE-PS5-GH-DDR PS5 payload.
#
#   make generate       regenerate the embedded web page and icon
#   make ps5            build the payload (requires PS5_PAYLOAD_SDK)
#   make verify         verify the existing ELF against these sources
#   make send PS5_HOST=ip
#                       build and send it to the console's payload loader

PS5_HOST ?= ps5
PS5_PORT ?= 9021

.PHONY: all generate ps5 verify send clean distclean
.DELETE_ON_ERROR:

all: ps5

src/web_page.c: web/index.html tools/gen_web_page.py
	python3 tools/gen_web_page.py $< $@

src/icon_data.c: assets/icon0.png tools/gen_icon_data.py
	python3 tools/gen_icon_data.py $< $@

generate:
	python3 tools/gen_web_page.py web/index.html src/web_page.c
	python3 tools/gen_icon_data.py assets/icon0.png src/icon_data.c

ps5: src/web_page.c src/icon_data.c
ifndef PS5_PAYLOAD_SDK
	$(error PS5_PAYLOAD_SDK is undefined)
endif
	rm -f dist/*.elf dist/*.elf.sha256
	rm -rf build/ps5
	$(MAKE) -f ps5.mk
	python3 tools/verify_build.py

verify:
	python3 tools/verify_build.py

send: ps5
	$(PS5_PAYLOAD_SDK)/bin/prospero-deploy -h $(PS5_HOST) -p $(PS5_PORT) dist/AnyACE-PS5-GH-DDR-*.elf

clean:
	rm -rf build

distclean: clean
	rm -f dist/*.elf dist/*.elf.sha256
