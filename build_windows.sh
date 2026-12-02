#!/bin/sh
# Builds the Windows package with llvm-mingw: TTT2 Client.exe (static SDL3, no extra DLLs). The controllers go to the
# game itself (its ttt2_pads.cpp, the maps from input.ini); the old XInput layer (input/) is no longer built or shipped.
set -e
W=${W:-/home/claude/work}
T=/opt/llvm-mingw/bin/x86_64-w64-mingw32
HERE=$(cd "$(dirname "$0")" && pwd)
I=$HERE/third_party/imgui
OUT=$W/out
mkdir -p "$OUT" "$W/obj"
$T-windres -I"$HERE/client" "$HERE/client/res/client.rc" -O coff -o "$W/obj/client_res.o"
# C libraries: Monocypher (update signatures), miniz (update zips)
for f in monocypher/monocypher monocypher/monocypher-ed25519 miniz/miniz miniz/miniz_tdef miniz/miniz_tinfl miniz/miniz_zip; do
  $T-clang -O2 -c -I"$HERE/third_party/monocypher" -I"$HERE/third_party/miniz" "$HERE/third_party/$f.c" -o "$W/obj/$(basename $f).o"
done
$T-clang++ -O2 -std=c++20 -DNDEBUG -mwindows -static \
  -I"$I" -I"$I/backends" -I"$W/sdl-install/include" \
  -I"$HERE/third_party/monocypher" -I"$HERE/third_party/miniz" \
  "$HERE/client/main.cpp" "$HERE/client/app.cpp" "$HERE/client/ui.cpp" "$HERE/client/sfx.cpp" "$HERE/client/pads.cpp" "$HERE/client/controls.cpp" "$HERE/client/game.cpp" "$HERE/client/page_home.cpp" "$HERE/client/page_social.cpp" "$HERE/client/page_clip.cpp" "$HERE/client/page_online.cpp" "$HERE/client/page_practice.cpp" "$HERE/client/page_settings.cpp" "$HERE/client/page_setup.cpp" "$HERE/client/builder.cpp" "$HERE/client/gamebuild.cpp" "$HERE/client/xdvdfs.cpp" "$HERE/client/updater.cpp" "$HERE/client/online.cpp" "$HERE/client/upnp.cpp" "$HERE/client/net_win.cpp" "$HERE/client/platform_win.cpp" \
  "$W/obj/monocypher.o" "$W/obj/monocypher-ed25519.o" "$W/obj/miniz.o" "$W/obj/miniz_tdef.o" "$W/obj/miniz_tinfl.o" "$W/obj/miniz_zip.o" \
  "$I/imgui.cpp" "$I/imgui_draw.cpp" "$I/imgui_tables.cpp" "$I/imgui_widgets.cpp" \
  "$I/backends/imgui_impl_sdl3.cpp" "$I/backends/imgui_impl_sdlrenderer3.cpp" "$W/obj/client_res.o" \
  -o "$OUT/TTT2 Client.exe" -L"$W/sdl-install/lib" -lSDL3 \
  -lwinhttp -lcrypt32 -lws2_32 -liphlpapi -ldwmapi -lversion -lsetupapi -lwinmm -limm32 -lole32 -loleaut32 -luuid -lcfgmgr32 -lgdi32 -ldxgi -lbcrypt -luser32 \
  -ladvapi32 -lshell32 -lhid -lwindowscodecs -Wl,--strip-all
echo "built: $OUT"
