#!/bin/bash
# Updates ttt2d on the server from this repository's alpha branch, in one line (as root, on the server):
#   curl -fsSL https://raw.githubusercontent.com/youspeakswahili/ttt2-client/alpha/server/deploy.sh | bash
# Backs up /var/lib/ttt2d first, fetches Go if this machine has none (or one too old), builds ttt2d from the source
# and installs it with install.sh (which keeps all data). Safe to run again.
set -euo pipefail
if [ "$(id -u)" -ne 0 ]; then echo "Run this as root."; exit 1; fi
GOVER=1.24.5
WORK=/opt/ttt2d-src

echo "== Backup of /var/lib/ttt2d"
if [ -d /var/lib/ttt2d ]; then
  B=/root/ttt2d-backup-$(date +%Y%m%d-%H%M%S).tar.gz
  tar czf "$B" -C /var/lib ttt2d
  echo "   $B"
fi

echo "== Tools"
command -v git >/dev/null 2>&1 || { apt-get update -qq && apt-get install -y -qq git; }
GO=/usr/local/go/bin/go
if ! [ -x "$GO" ] || ! "$GO" version | grep -qE 'go1\.(2[4-9]|[3-9][0-9])'; then
  echo "   fetching Go $GOVER"
  curl -fsSL "https://go.dev/dl/go$GOVER.linux-amd64.tar.gz" -o /tmp/go.tgz
  rm -rf /usr/local/go && tar -C /usr/local -xzf /tmp/go.tgz && rm -f /tmp/go.tgz
fi
"$GO" version

echo "== Source"
if [ -d "$WORK/.git" ]; then
  git -C "$WORK" fetch -q --depth 1 origin alpha && git -C "$WORK" reset -q --hard FETCH_HEAD
else
  rm -rf "$WORK" && git clone -q --depth 1 -b alpha https://github.com/youspeakswahili/ttt2-client.git "$WORK"
fi
git -C "$WORK" log --oneline -1

echo "== Build"
cd "$WORK/server"
CGO_ENABLED=0 GOFLAGS=-trimpath HOME=/root "$GO" build -o ttt2d .
./ttt2d -version

echo "== Install"
bash install.sh
