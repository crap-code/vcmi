#!/usr/bin/env bash
# Builds the VCMI dependencies that devkitPro does not package and installs them into
# $DEVKITPRO/portlibs/switch. See docs/developers/Building_Switch.md
set -euo pipefail

BOOST_VERSION=1.86.0
ICONV_VERSION=1.17
LUA_VERSION=5.4.7
SQUISH_VERSION=1.15
TBB_VERSION=2022.3.0

: "${DEVKITPRO:=/opt/devkitpro}"
PREFIX="$DEVKITPRO/portlibs/switch"
SOURCES="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
WORK="${1:-$PWD/switch-deps}"
export PATH="$DEVKITPRO/devkitA64/bin:$PATH"

CC=aarch64-none-elf-gcc
CXX=aarch64-none-elf-g++
AR=aarch64-none-elf-ar
FLAGS="-O2 -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIC -ftls-model=local-exec -ffunction-sections -fdata-sections -D__SWITCH__ -isystem $DEVKITPRO/libnx/include"

mkdir -p "$WORK"
cd "$WORK"

# fetch <directory> <url>: downloads and extracts an archive into an empty directory
fetch()
{
	[ -f "$1.tar.gz" ] || { curl -fL --retry 3 -o "$1.tar.gz.part" "$2" && mv "$1.tar.gz.part" "$1.tar.gz"; }
	rm -rf "$1"
	mkdir "$1"
	tar -xzf "$1.tar.gz" -C "$1" --no-same-owner ${3:---strip-components=1}
}

# install_cmake <directory> <CMake arguments...>
# Extra compiler flags go into CFLAGS and CXXFLAGS: CMAKE_CXX_FLAGS would replace the flags of the toolchain
install_cmake()
{
	cmake -G Ninja -S "$1" -B "$1/build" \
		-DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" \
		-DCMAKE_INSTALL_PREFIX="$PREFIX" \
		-DCMAKE_BUILD_TYPE=Release \
		-DBUILD_SHARED_LIBS=OFF \
		"${@:2}"
	cmake --build "$1/build"
	cmake --install "$1/build"
}

cp -r "$SOURCES/include/." "$PREFIX/include/"
# CMake links static libraries with libdl, which does not exist without shared libraries
"$AR" cr "$PREFIX/lib/libdl.a"

echo "== Boost"
fetch boost "https://github.com/boostorg/boost/releases/download/boost-$BOOST_VERSION/boost-$BOOST_VERSION-cmake.tar.gz"
# Asio wakes up its event loop through a pipe, or through a socket on systems without pipes
(
	cd boost/libs/asio/include/boost/asio/detail
	sed -i 's/defined(__CYGWIN__)/defined(__CYGWIN__) || defined(__SWITCH__)/' \
		select_interrupter.hpp socket_select_interrupter.hpp impl/socket_select_interrupter.ipp \
		signal_blocker.hpp null_signal_blocker.hpp
)
CFLAGS="-DHAVE_MMAP=0" CXXFLAGS="-D__unix" \
install_cmake boost -DBOOST_INCLUDE_LIBRARIES="filesystem;program_options" -DBOOST_INSTALL_LAYOUT=system
# header-only libraries
for headers in boost/libs/*/include boost/libs/*/*/include; do
	cp -r "$headers/." "$PREFIX/include/"
done

echo "== oneTBB"
fetch tbb "https://github.com/uxlfoundation/oneTBB/archive/refs/tags/v$TBB_VERSION.tar.gz"
# No ucontext.h and no shared libraries in libnx
sed -i 's/^#define __TBB_RESUMABLE_TASKS  .*/#define __TBB_RESUMABLE_TASKS 0/' tbb/include/oneapi/tbb/detail/_config.h
sed -i 's/#include <dlfcn.h>//' tbb/src/tbb/allocator.cpp tbb/src/tbb/dynamic_link.cpp
# No posix_memalign() either, use the memalign() branch
sed -i 's/defined(__ANDROID__)/defined(__ANDROID__) || defined(__SWITCH__)/' tbb/src/tbb/allocator.cpp
CXXFLAGS="-D__unix__ -D__TBB_DYNAMIC_LOAD_ENABLED=0 -D__TBB_WEAK_SYMBOLS_PRESENT=0" \
install_cmake tbb -DTBB_TEST=OFF -DTBB_STRICT=OFF -DTBBMALLOC_BUILD=OFF -DTBB_ENABLE_IPO=OFF

echo "== libiconv"
fetch iconv "https://ftp.gnu.org/pub/gnu/libiconv/libiconv-$ICONV_VERSION.tar.gz"
(
	cd iconv
	./configure --host=aarch64-none-elf --prefix="$PREFIX" --enable-static --disable-shared --disable-nls \
		CC="$CC" CFLAGS="$FLAGS -std=gnu17" LDFLAGS="-specs=$DEVKITPRO/libnx/switch.specs"
	# only the library: the programs do not build with newlib
	make -C libcharset all
	make -C libcharset install-lib libdir="$PWD/lib" includedir="$PWD/lib"
	make -C lib
	cp lib/.libs/libiconv.a "$PREFIX/lib/"
	cp include/iconv.h.inst "$PREFIX/include/iconv.h"
)

echo "== Lua"
fetch lua "https://www.lua.org/ftp/lua-$LUA_VERSION.tar.gz"
make -C lua/src liblua.a CC="$CC" AR="$AR rcu" RANLIB=true MYCFLAGS="$FLAGS"
cp lua/src/liblua.a "$PREFIX/lib/"
cp lua/src/{lua.h,luaconf.h,lualib.h,lauxlib.h,lua.hpp} "$PREFIX/include/"

echo "== libsquish"
fetch squish "https://downloads.sourceforge.net/libsquish/libsquish-$SQUISH_VERSION.tgz" --strip-components=0
make -C squish libsquish.a CXX="$CXX" AR="$AR" CXXFLAGS="$FLAGS"
cp squish/libsquish.a "$PREFIX/lib/"
cp squish/squish.h "$PREFIX/include/"
