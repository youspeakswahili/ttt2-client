#!/bin/bash
# One release, every step, in order - nothing shipped stale.
# The player's PC builds ttt2.exe from the game kit (lib/libttt2own.a = our game code), so the kit MUST be rebuilt
# from the current sources every release (MEASURED 2026-12-01: 0.5.17/0.5.18 shipped a kit from before their own
# game-code changes - none of them ran on players' PCs).
# usage: release.sh <version, e.g. 0.5.19>
set -euo pipefail
V=$1
DEV=/home/claude/ttt2-dev/game
WB=/home/claude/wb
CL=/home/claude/ttt2-client
PKG="/tmp/pkg/TTT2 Client"
OUTS=/mnt/attach/outputs

echo "== 1. sources -> build tree"
rm -rf "$WB/ttt2/src" && cp -a "$DEV/src" "$WB/ttt2/src"
diff -rq "$DEV/src" "$WB/ttt2/src"
# the game's own version in its log ("TTT2 game build ..."): this release's
sed -i "s/set(TTT2_GAME_VERSION \"[^\"]*\")/set(TTT2_GAME_VERSION \"$V-alpha\")/" "$DEV/CMakeLists.txt" "$WB/ttt2/CMakeLists.txt"

echo "== 2. SDK patch kept in the repo"
git -C "$WB/sdk" diff HEAD > "$DEV/sdk/rexglue-sdk.patch"

echo "== 3. game + SDK build"
ninja -C "$WB/ttt2/out" > /tmp/rel_build.log 2>&1 || { tail -30 /tmp/rel_build.log; exit 1; }

echo "== 4. game kit (our code as libttt2own.a)"
python3 /home/claude/gamekit/make_kit.py /home/claude/gamekit/kit > /tmp/rel_kit.log 2>&1 || { tail -30 /tmp/rel_kit.log; exit 1; }
# every source newer than the kit would mean a stale kit
for f in "$DEV"/src/*.cpp "$DEV"/src/*.h; do
  [ "$f" -nt /home/claude/gamekit/kit/lib/libttt2own.a ] && { echo "STALE KIT: $f is newer"; exit 1; }
done

echo "== 5. client $V"
sed -i -E "s/#define TTT2_CLIENT_VERSION \"[^\"]+\"/#define TTT2_CLIENT_VERSION \"$V-alpha\"/; s/#define TTT2_CLIENT_VERSION_COMMAS .*/#define TTT2_CLIENT_VERSION_COMMAS $(echo $V | tr . ,| sed 's/,/, /g'), 0/" "$CL/client/version.h"
grep TTT2_CLIENT_VERSION "$CL/client/version.h"
(cd "$CL" && bash build_windows.sh > /tmp/rel_client.log 2>&1) || { tail -30 /tmp/rel_client.log; exit 1; }

echo "== 6. package"
cp "/home/claude/work/out/TTT2 Client.exe" "$PKG/"
rm -rf "$PKG/game kit"; cp -r /home/claude/gamekit/kit "$PKG/game kit"
SO="$WB/sdk/out/win-amd64"
for f in "$PKG/game build"/*.dll "$PKG/game build/rexglue.exe"; do cp "$SO/$(basename "$f")" "$f"; done
# the game itself is never in the package: it holds the disc's code, and every player's PC builds its own from the
# kit (MEASURED 2026-12-01: 0.5.19 to 0.5.23 carried our own ttt2.exe in "game build" - unused by the client, but there)
rm -f "$PKG/game build/ttt2.exe"
# the list the game prepares its shaders from (tools/make_pipeline_list.py; no shader code in it)
cp "$DEV/pipelines.lst" "$PKG/game build/pipelines.lst"
cmp "$PKG/game kit/lib/libttt2own.a" /home/claude/gamekit/kit/lib/libttt2own.a
rm -f "$OUTS/TTT2-Client-$V-alpha-unsigned.zip"
(cd /tmp/pkg && zip -qr9 "$OUTS/TTT2-Client-$V-alpha-unsigned.zip" "TTT2 Client")
if unzip -l "$OUTS/TTT2-Client-$V-alpha-unsigned.zip" | grep -qiE "ttt2\.exe|default\.xex|\.xsh|\.xpso|ttt2_funcs|ttt2_recomp"; then
  echo "GAME FILES IN THE PACKAGE - not released"; rm -f "$OUTS/TTT2-Client-$V-alpha-unsigned.zip"; exit 1
fi
sed "s/0\.5\.16/$V/g" "$OUTS/SIGN_TTT2_0.5.16.bat" > "$OUTS/SIGN_TTT2_$V.bat"
ls -la "$OUTS/TTT2-Client-$V-alpha-unsigned.zip" "$OUTS/SIGN_TTT2_$V.bat"
echo "== done: $V"
