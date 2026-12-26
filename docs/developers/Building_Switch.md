# Building VCMI for Nintendo Switch

The Switch build is a homebrew application (`.nro`) made with devkitPro's devkitA64 toolchain and libnx. It is a single static executable: the server runs in a thread of the client, as on Android and iOS, and the launcher and map editor are not built.

## Prerequisites

The devkitPro Docker image contains the toolchain, SDL2 and ffmpeg. Without Docker, install [devkitPro pacman](https://devkitpro.org/wiki/Getting_Started) and the packages `switch-dev`, `switch-sdl2`, `switch-sdl2_image`, `switch-sdl2_mixer`, `switch-sdl2_ttf`, `switch-ffmpeg`, `switch-zlib`, `switch-bzip2`, plus CMake and Ninja.

## Dependencies

devkitPro does not package Boost, libiconv, Lua 5.4 and libsquish. Scripts in `switch/deps` build them and install them into `$DEVKITPRO/portlibs/switch`. From the repository root:

```sh
docker run -it --name vcmi-switch -v "$PWD":/src devkitpro/devkita64 bash

# in the container
export SRCROOT=/tmp/deps
bash /src/switch/deps/build-boost.sh
bash /src/switch/deps/build-iconv.sh
bash /src/switch/deps/build-small-deps.sh
```

Leaving the shell stops the container but keeps the dependencies. `docker start -ai vcmi-switch` returns to it.

## Build

```sh
JOBS=8 bash /src/switch/build-vcmi-switch.sh /tmp/build
```

Arguments after the build directory are passed to CMake. The result is `/tmp/build/bin/vcmiclient.nro`, with `config`, `Mods` and `scripts` in its RomFS. `vcmiclient.elf` next to it has the symbols for `aarch64-none-elf-addr2line`.

Each target has a precompiled header of about 300 MB. Keep the build directory on a disk of the container, not on a directory shared with a macOS or Windows host.

## Testing in an emulator

An emulator that runs homebrew, such as [Eden](https://eden-emu.dev/), can start the `.nro` directly. Copy the Heroes III `Data`, `Maps` and `Mp3` directories to `switch/vcmi` in the emulator's `sdmc` directory. The log is written to `sdmc/switch/vcmi-cache/VCMI_Client_log.txt`.

With Eden 0.2.1 on macOS, disable multicore CPU emulation: with it enabled, the emulator crashes when the game starts its server.

## Differences from other platforms

- `VCMI_SWITCH` is defined in `Global.h` together with `VCMI_UNIX` and `VCMI_MOBILE`.
- `switch/tbb-shim` replaces oneTBB, which has no Switch version. Algorithms run in order on the calling thread. `AsyncRunner` runs AI tasks on its own worker threads. The CMake option `ENABLE_SWITCH_SHIM` uses the shim on desktop, to test it with sanitizers.
- `switch/compat` has the headers and functions that Boost.Asio expects and newlib or libnx lack, and wrappers for `pthread_create`, `memalign` and `sbrk`.
- MMAI is disabled, because onnxruntime has no Switch version.
- The log file has no `trace` and `debug` records, because writing to the SD card is slow.
- When the executable runs as an installed title instead of a `.nro`, user data is stored in the title's save data.
