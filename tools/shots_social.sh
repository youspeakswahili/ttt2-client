#!/bin/sh
# Screenshots of the client's LOBBIES and FRIENDS tabs against a real local server with six signed-in players
# (tests/social_test.cpp, "hold"). Output: /tmp/shots/*.png
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
W=${W:-/home/claude/work}
sh "$HERE/tools/build_linux_ui.sh" > /dev/null
rm -f /tmp/social_hold.log
(sh "$HERE/tools/run_social_test.sh" hold 150 > /tmp/social_hold.log 2>&1 &)
for i in $(seq 1 120); do grep -q "^holding\|FAILED" /tmp/social_hold.log 2>/dev/null && break; sleep 1; done
grep -q "^holding" /tmp/social_hold.log || { tail -5 /tmp/social_hold.log; exit 1; }
read PORT FP < /tmp/social_test_server.txt
mkdir -p /tmp/shots
export SDL_VIDEODRIVER=offscreen SDL_RENDER_DRIVER=software SDL_AUDIODRIVER=dummy TTT2_FAKE_INSTALL=1 TTT2_SHOT_FRAMES=${FRAMES:-30}
shot() { # account dir, tab, name
  H=/tmp/shots/home_$1_$3
  rm -rf "$H"; mkdir -p "$H"; cp -r /tmp/social_test/$1 "$H/TTT2Client"
  printf '[client]\ninstall_dir=C:\\Games\\TTT2\n[server]\nhost=127.0.0.1\nport=%s\nfingerprint=%s\n' "$PORT" "$FP" > "$H/TTT2Client/client.ini"
  TTT2_FAKE_HOME=$H TTT2_FAKE_TAB=$2 timeout 80 "$W/linux/client_linux" --shot 1 /tmp/shots/$3.bmp
  python3 -c "from PIL import Image; Image.open('/tmp/shots/$3.bmp').save('/tmp/shots/$3.png')"
}
shot a 2 friends
shot a 1 tournament
shot e 1 rooms
ls /tmp/shots/*.png
