# AnyACE-PS5-GH-DDR

**AnyACE-PS5-GH-DDR** is a PS5 payload for using Guitar Hero and Dance Dance Revolution controllers through supported Raphnet adapters. This version includes Guitar Hero and DDR profiles, per-pad remapping, and temporary safe-menu navigation for controllers with raphnet adapters.

AnyACE-PS5-GH-DDR features: <br />
Guitar Hero and Konami DDR profiles, per-pad remapping, and temporary safe-menu navigation for supported controllers with raphnet adapters.

Limitations: <br />
Only GH1 PS2 currently works with frets and strumming. 
GH2+ on PS2 requires tap to strum 
Requires switching users, ports, and profiles. 
Several profiles have not been configured yet, such as Wii GH/RB games 


## Install and use

1. Download `AnyACE-PS5-GH-DDR-v4.elf` from the project’s GitHub Release, or build it from source below.
2. Load the ELF. 
3. Open the web-menu address shown by AnyACE on a device that can reach the console.
4. Connect the Raphnet adapter and controller. Open **Remap**, confirm the detected **Connected controller** family, choose the appropriate game preset, and press **Apply & Save**.
5. Supported PS2 Gibson SG and Wii Les Paul controllers default to temporary safe-menu navigation when connected. Choose and save a game preset to leave menu mode, or set that guitar’s **Menu on connect** option to **Restore saved remap**.
6. Configure the emulator’s own input type separately. The adapter binding remains **Controller**; an AnyACE remap profile does not change the emulator’s Guitar/DualShock input setting.

Do not run AnyACE-PS5-GH-DDR alongside another payload that uses the same state directory. For compatibility with existing installations, this fork retains the inherited `/data/anypad` state path and internal `ANYPAD_*`/`X-AnyPad` identifiers; those are compatibility details, not the public project name. Consult your jailbreak and payload-loader documentation for console-specific installation and safety instructions.

## Testing status

`make verify` checks the built ELF and its embedded assets; it is not a substitute for testing on a PS5. Before publishing, record the tested firmware, payload loader, Raphnet adapter, and controller models in the release notes. Do not claim compatibility beyond the combinations actually tested.

## Build

Requirements:

- Python 3 and `make`.
- The [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk), unpacked, with its Clang/LLD 18 toolchain for a local build.
- Docker and an Ubuntu 24.04-based image with Clang 18 and LLD 18 only for the optional container build.

Build and verify locally:

```sh
PS5_PAYLOAD_SDK=/path/to/ps5-payload-sdk make ps5
make verify
```

The current build produces `dist/AnyACE-PS5-GH-DDR-v4.elf`. `make verify` requires that built ELF to be present; it checks the ELF architecture, version marker, embedded web page, presets, and selected runtime invariants. `make ps5` rebuilds generated sources when their inputs are newer, removes stale ELF files, builds, and runs the verifier.

To use the optional Docker helper, first build its image and then run the helper:

```sh
docker build -t anyace-ps5-gh-ddr-build -f tools/Dockerfile .
tools/build-elf-docker.sh /path/to/ps5-payload-sdk
```

The helper prints the ELF’s SHA-256 after building. It does not create a checksum sidecar. To deploy directly to a payload loader:

```sh
PS5_PAYLOAD_SDK=/path/to/ps5-payload-sdk \
  make send PS5_HOST=<console-ip>
```

`src/web_page.c` is generated from `web/index.html`, and `src/icon_data.c` from `assets/icon0.png`; do not edit those generated files directly. Run `make generate` after changing the page or icon. `make clean` removes object files; `make distclean` also removes the ELF.

## Attribution and license

This project is a fork of [AnyACE-PS5](https://github.com/blitzaceking-ux/AnyACE-PS5) by Ace (`blitzaceking-ux`), itself based on [AnyPad-PS5](https://github.com/sinfiltros/AnyPad-PS5) by `sinfiltros`. The source retains additional in-file notices; for example, `src/gip.h` and `src/usb_pads.h` identify FGG-XSense material. Please preserve those notices when redistributing.

Fork-specific changes are copyright © 2026 radicalten. The project is distributed under the **GNU General Public License version 3 or (at your option) any later version** (`GPL-3.0-or-later`). See [`LICENSE`](LICENSE) for the full license text.
