# Hosting the web installer

Small containers: `web` (nginx, the page and the firmware file), `updater` (every 15 minutes, takes the newest GitHub
release if its checksum is right) and, if wanted, `relay` (Mosquitto, only for installs).

    /opt/aqm-lite/   docker-compose.yml  nginx.conf  mosquitto.conf  acl  update.sh
    /opt/aqm-lite/site/   index.html  flasher.js  device.webp  hold-strip.gif  manifest.json  cgdn1-X.Y.Z.ota.bin  backup-tool-N.ota.bin

    chown 100:101 site site/manifest.json    # the updater writes here
    docker compose up -d                     # the page only, on 127.0.0.1:8092
    docker compose --profile relay up -d     # plus the relay: port 1883, WebSocket on 127.0.0.1:8093

The web server in front needs HTTPS, `/` to 8092 and, with the relay, `/mqtt` (WebSocket) to 8093.

`manifest.json`: `{"file":"cgdn1-0.3.24.ota.bin","version":"0.3.24"}` (no spaces; the updater changes both). With the own relay, add
`"relay": {"name": "…", "host": "HOST", "port": 1883, "ws": "wss://HOST/mqtt"}`; without it the page offers public ones.
`"backup":"backup-tool-1.ota.bin"` adds the check and backup step. Build the tool with `tools/dev.sh backuptool`. Don't name it
`cgdn1-…`: the updater deletes old files of that name. Without it the page only accepts firmware 4.8.5.
The firmware's address must answer directly (no redirect) and be at most 127 characters.
