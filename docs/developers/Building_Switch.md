# Building VCMI for Nintendo Switch

The result is a homebrew application, `vcmiclient.nro`, that contains the game client, the server and the VCMI game files.

## Requirements

- [devkitPro](https://devkitpro.org/wiki/Getting_Started) with the `switch-dev` and `switch-portlibs` package groups, or the [`devkitpro/devkita64`](https://hub.docker.com/r/devkitpro/devkita64) Docker image, which contains both
- CMake and Ninja

`DEVKITPRO` must be set to the devkitPro directory, usually `/opt/devkitpro`.

## Install dependencies

devkitPro does not package Boost, oneTBB, libiconv, Lua 5.4 and libsquish. This script builds them and installs them into `$DEVKITPRO/portlibs/switch`:

```sh
switch/install-deps.sh
```

## Build VCMI

```sh
cmake --preset switch-release
cmake --build out/build/switch-release
```

## Test in an emulator

The application starts in emulators that support homebrew. Copy the Heroes III `Data`, `Maps` and `Mp3` directories to `switch/vcmi` on the emulated SD card. The log is written to `switch/vcmi-cache/VCMI_Client_log.txt`.

- [Ryubing](https://ryujinx.app/) 1.4.0 works.
- [Eden](https://eden-emu.dev/) 0.2.1 on macOS crashes when the server starts, unless multicore CPU emulation is disabled.
