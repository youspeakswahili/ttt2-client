#!/bin/sh
# Builds ttt2d and tests/social_test.cpp, runs the test against a fresh local server. Extra arguments go to the test
# ("hold 300": stay signed in for 300 s afterwards, for UI screenshots - the server keeps running that long too).
set -e
W=${W:-/home/claude/work}
HERE=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$W/tests" "$W/linux"
(cd "$HERE/server" && go build -o "$W/tests/ttt2d" .)
for f in miniz/miniz miniz/miniz_tdef miniz/miniz_tinfl miniz/miniz_zip; do
  [ -f "$W/linux/$(basename $f).o" ] || cc -O1 -c -I"$HERE/third_party/miniz" "$HERE/third_party/$f.c" -o "$W/linux/$(basename $f).o"
done
c++ -O1 -std=c++20 -I"$W/sdl-linux-install/include" -I"$HERE/third_party/miniz" -I"$HERE/third_party/monocypher" \
  "$HERE/tests/social_test.cpp" "$HERE/client/online.cpp" "$HERE/client/net_posix.cpp" "$HERE/client/platform_posix.cpp" "$HERE/client/upnp.cpp" \
  "$W"/linux/miniz*.o -o "$W/tests/social_test" -L"$W/sdl-linux-install/lib" -lSDL3 -lssl -lcrypto -lpthread -ldl -lm
D=$(mktemp -d)
PORT=${PORT:-18443}
"$W/tests/ttt2d" -listen 127.0.0.1:$PORT -udp 127.0.0.1:$((PORT + 1)) -data "$D" > "$D/server.log" 2>&1 &
S=$!
trap 'kill $S 2>/dev/null' EXIT
sleep 1
FP=$("$W/tests/ttt2d" -data "$D" -fingerprint)
echo "$PORT $FP" > /tmp/social_test_server.txt
"$W/tests/social_test" $PORT "$FP" "$@"
