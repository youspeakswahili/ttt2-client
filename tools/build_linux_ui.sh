#!/bin/sh
# Builds the client for Linux (the stand-in platform layer: nothing installs or launches) to look at its pages:
#   client_linux --shot <page 0-5> <file.bmp>     with TTT2_FAKE_HOME, TTT2_FAKE_INSTALL, TTT2_FAKE_VIEW, TTT2_FAKE_TAB
set -e
W=${W:-/home/claude/work}
HERE=$(cd "$(dirname "$0")/.." && pwd)
I=$HERE/third_party/imgui
mkdir -p "$W/linux"
for f in monocypher/monocypher monocypher/monocypher-ed25519 miniz/miniz miniz/miniz_tdef miniz/miniz_tinfl miniz/miniz_zip; do
  [ -f "$W/linux/$(basename $f).o" ] || cc -O1 -c -I"$HERE/third_party/monocypher" -I"$HERE/third_party/miniz" "$HERE/third_party/$f.c" -o "$W/linux/$(basename $f).o"
done
SRC=$(ls "$HERE"/client/*.cpp | grep -v "_win.cpp")
c++ -O1 -std=c++20 -I"$I" -I"$I/backends" -I"$W/sdl-linux-install/include" -I"$HERE/third_party/monocypher" -I"$HERE/third_party/miniz" \
  $SRC "$W"/linux/*.o "$I/imgui.cpp" "$I/imgui_draw.cpp" "$I/imgui_tables.cpp" "$I/imgui_widgets.cpp" \
  "$I/backends/imgui_impl_sdl3.cpp" "$I/backends/imgui_impl_sdlrenderer3.cpp" \
  -o "$W/linux/client_linux" -L"$W/sdl-linux-install/lib" -lSDL3 -lssl -lcrypto -lpthread -ldl -lm
echo "built: $W/linux/client_linux"
