#!/bin/sh
# Keeps site/ on the newest GitHub release. The original firmware can't follow GitHub's redirects, so the file is
# served from here. SHA256SUMS names the file (and so the version) and proves the download is complete.
REPO=https://github.com/legion1581/qingping-air-monitor-lite-firmware/releases
cd /site || exit 1
check() {
  line=$(curl -fsSL -m 60 --proto '=https' --proto-redir '=https' "$REPO/latest/download/SHA256SUMS" | grep -E '^[0-9a-f]{64}  cgdn1-[0-9]+\.[0-9]+\.[0-9]+\.ota\.bin$' | head -n 1)
  [ -n "$line" ] || { echo "no release found"; return 1; }
  sum=${line%% *}; file=${line##* }; ver=${file#cgdn1-}; ver=${ver%.ota.bin}
  if ! echo "$sum  $file" | sha256sum -cs 2>/dev/null; then
    echo "fetching $file"
    curl -fsSL -m 300 --proto '=https' --proto-redir '=https' -o .new "$REPO/download/v$ver/$file" || { rm -f .new; echo "download failed"; return 1; }
    echo "$sum  .new" | sha256sum -cs || { rm -f .new; echo "wrong checksum, keeping the old version"; return 1; }
    chmod 644 .new; mv .new "$file"
  fi
  grep -q "\"file\":\"$file\"" manifest.json && return 0
  sed -e "s/\"file\":\"[^\"]*\"/\"file\":\"$file\"/" -e "s/\"version\":\"[^\"]*\"/\"version\":\"$ver\"/" manifest.json > .manifest &&
    chmod 644 .manifest && mv .manifest manifest.json && echo "now offering $ver"
  # keep the previous file: an install may still be downloading it
  ls -t cgdn1-*.ota.bin | tail -n +3 | xargs -r rm -f
}
if [ "$1" = once ]; then check; exit; fi
while :; do check; sleep 900; done
