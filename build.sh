#!/bin/sh
# Builds both plugins and the installable zip into build/.
# Needs MinGW-w64 and zip; on Debian/Ubuntu:
#   apt install g++-mingw-w64-x86-64 g++-mingw-w64-i686 zip
set -e
cd "$(dirname "$0")"
mkdir -p build
FLAGS="-O2 -Wall -Wextra -shared -static -s -fno-exceptions -fno-rtti -finput-charset=UTF-8
  src/heicview.cpp src/heicview.def
  -lole32 -loleaut32 -lgdi32 -luser32 -luuid -lshlwapi -lwindowscodecs
  -Wl,--kill-at,--enable-stdcall-fixup"
x86_64-w64-mingw32-g++ -o build/heicview.wlx64 $FLAGS
i686-w64-mingw32-g++ -o build/heicview.wlx $FLAGS
cp pluginst.inf LICENSE README.md build/
cd build
rm -f HeicView.zip
zip -q HeicView.zip pluginst.inf heicview.wlx heicview.wlx64 LICENSE README.md
