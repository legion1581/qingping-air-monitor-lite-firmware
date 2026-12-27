#!/bin/sh
# Keeps site/ on the newest GitHub release: the firmware and the backup tool that belongs to it. The original
# firmware can't follow GitHub's redirects, so the files are served from here. SHA256SUMS names the files (and so the
# version) and proves the downloads are complete.
REPO=https://github.com/legion1581/qingping-air-monitor-lite-firmware/releases
get() { curl -fsSL --proto '=https' --proto-redir '=https' "$@"; }
# fetch SUM FILE VERSION
fetch() {
  echo "$1  $2" | sha256sum -cs 2>/dev/null && return 0
  echo "fetching $2"
  get -m 300 -o .new "$REPO/download/v$3/$2" || { rm -f .new; echo "download failed"; return 1; }
  echo "$1  .new" | sha256sum -cs || { rm -f .new; echo "wrong checksum, keeping the old version"; return 1; }
  chmod 644 .new; mv .new "$2"
}
check() {
  sums=$(get -m 60 "$REPO/latest/download/SHA256SUMS")
  line=$(echo "$sums" | grep -E '^[0-9a-f]{64}  cgdn1-[0-9]+\.[0-9]+\.[0-9]+\.ota\.bin$' | head -n 1)
  [ -n "$line" ] || { echo "no release found"; return 1; }
  sum=${line%% *}; file=${line##* }; ver=${file#cgdn1-}; ver=${ver%.ota.bin}
  fetch "$sum" "$file" "$ver" || return 1
  sed -e "s/\"file\":\"[^\"]*\"/\"file\":\"$file\"/" -e "s/\"version\":\"[^\"]*\"/\"version\":\"$ver\"/" manifest.json > .manifest || return 1
  # releases before 0.3.25 may come without the tool: then the one in manifest.json stays
  tool=backup-tool-$ver.ota.bin
  line=$(echo "$sums" | grep -F "  $tool" | grep -E '^[0-9a-f]{64}  backup-tool-[0-9.]+\.ota\.bin$' | head -n 1)
  if [ -n "$line" ]; then
    fetch "${line%% *}" "$tool" "$ver" || { rm -f .manifest; return 1; }
    sed "s/\"backup\":\"[^\"]*\"/\"backup\":\"$tool\"/" .manifest > .manifest2 && mv .manifest2 .manifest
  fi
  # both files are here: switch to them in one step
  if cmp -s .manifest manifest.json; then rm -f .manifest; return 0; fi
  chmod 644 .manifest && mv .manifest manifest.json && echo "now offering $ver"
  # keep the previous files: an install may still be downloading them
  ls -t cgdn1-*.ota.bin | tail -n +3 | xargs -r rm -f
  ls -t backup-tool-*.ota.bin | tail -n +3 | xargs -r rm -f
}
cd /site || exit 1
if [ "$1" = once ]; then check; exit; fi
while :; do check; sleep 900; done
