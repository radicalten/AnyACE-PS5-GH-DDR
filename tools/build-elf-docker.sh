#!/bin/sh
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

# Builds AnyACE without installing anything: the official PS5 payload SDK
# (the release zip, unpacked) mounted read-only into a container with clang 18
# and lld 18 for linux/amd64. For the current version, the ELF is
# dist/AnyACE-PS5-GH-DDR-v4.elf. The version comes from src/version.h, and its
# SHA-256 is printed after the build.
#
#   tools/build-elf-docker.sh /path/to/ps5-payload-sdk [image]
#
# The default image is any Ubuntu 24.04 one with clang-18 and lld-18, e.g. one
# made from:  FROM ubuntu:24.04 / RUN apt-get update && apt-get install -y clang-18 lld-18
set -e
SDK="${1:?usage: $0 /path/to/ps5-payload-sdk [image]}"
IMAGE="${2:-anyace-ps5-gh-ddr-build}"
PROJ="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="$(sed -n 's/^#define ANYPAD_VERSION "\(.*\)"/\1/p' "$PROJ/src/version.h")"
[ -n "$VERSION" ] || { echo "no version in src/version.h" >&2; exit 1; }
OUT="dist/AnyACE-PS5-$VERSION.elf"
mkdir -p "$PROJ/dist"
# Generate on the host before entering the minimal build container.
python3 "$PROJ/tools/gen_web_page.py" "$PROJ/web/index.html" "$PROJ/src/web_page.c"
# Do not let an older payload satisfy the post-build freshness checks.
rm -f "$PROJ"/dist/*.elf "$PROJ"/dist/*.elf.sha256
# The sources are the SRCS list of ps5.mk, so both builds compile the same files.
SRCS="$(sed -n '/^SRCS :=/,/[^\\]$/p' "$PROJ/ps5.mk" | sed 's/^SRCS :=//; s/\\//g' | tr -s ' \n' ' ')"
[ -n "$SRCS" ] || { echo "no SRCS in ps5.mk" >&2; exit 1; }

docker run --rm --platform linux/amd64 -e OUT="$OUT" -e SRCS="$SRCS" \
  -v "$SDK":/opt/ps5-payload-sdk-ro:ro -v "$PROJ":/work "$IMAGE" bash -c '
set -e
cp -r /opt/ps5-payload-sdk-ro /opt/ps5-payload-sdk
export PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
# the SDK wrappers ask llvm-config where LLVM lives
printf "#!/bin/sh\ncase \"\$1\" in --bindir) echo /usr/lib/llvm-18/bin;; --version) echo 18.1.3;; *) exit 1;; esac\n" \
  > /usr/local/bin/llvm-config
chmod +x /usr/local/bin/llvm-config
CC=$PS5_PAYLOAD_SDK/bin/prospero-clang
cd /work
rm -rf build/elf && mkdir -p build/elf
OBJS=""
for src in $SRCS; do
  f=$(basename "$src" .c)
  $CC -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -O2 -Isrc -c "$src" -o build/elf/$f.o
  OBJS="$OBJS build/elf/$f.o"
done
$CC -o "$OUT" $OBJS -lScePad -lSceUserService -lSceSystemService -lSceAppInstUtil -ldl
'
cd "$PROJ"
sha256sum "$OUT"
ls -la "$OUT"
python3 "$PROJ/tools/verify_build.py"
