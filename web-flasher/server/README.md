# Hosting the web installer

Small containers: `web` (nginx, the page and the firmware file), `updater` (every 15 minutes, takes the newest GitHub
release, firmware and backup tool, if the checksums are right) and, if wanted, `relay` (Mosquitto, only for installs).

    /opt/aqm-lite/   docker-compose.yml  nginx.conf  mosquitto.conf  acl  update.sh
    /opt/aqm-lite/site/   index.html  flasher.js  device.webp  hold-strip.gif  manifest.json  cgdn1-X.Y.Z.ota.bin  backup-tool-X.Y.Z.ota.bin

    chown 100:101 site site/manifest.json    # the updater writes here
    docker compose up -d                     # the page only, on 127.0.0.1:8092
    docker compose --profile relay up -d     # plus the relay: port 1883, WebSocket on 127.0.0.1:8093

The web server in front needs HTTPS, `/` to 8092 and, with the relay, `/mqtt` (WebSocket) to 8093.

`manifest.json`: `{"file":"cgdn1-0.3.24.ota.bin","version":"0.3.24"}` (no spaces; the updater changes both, and `backup`). With the own relay, add
`"relay": {"name": "…", "host": "HOST", "port": 1883, "ws": "wss://HOST/mqtt"}`; without it the page offers public ones.
`"backup":"backup-tool-0.3.24.ota.bin"` adds the check and backup step. Every release contains it (`tools/release.sh`); to build only
the tool: `tools/dev.sh backuptool`. The updater keeps the newest two of each file. Without it the page only accepts firmware 4.8.5.
The firmware's address must answer directly (no redirect) and be at most 127 characters.

## Statistics

`stats` counts installs: the page reports each step to `/stat`, and nginx logs every firmware download without the address.
`/admin` shows the numbers. It has its own password page; serve it over HTTPS only (the login cookie needs it):

    mkdir -p stats data log; touch log/downloads.log; chown -R 100:101 data log    # stats/ = stats.py, admin.html
    docker compose up -d stats
    docker exec -i aqm-lite-stats python3 -IB /app/stats.py passwd    # type the password, press Enter

    ProxyPass /stat  http://127.0.0.1:8094/stat
    ProxyPass /admin http://127.0.0.1:8094/admin

Change the password on the page itself, or with the same `passwd` command if you forgot it.
The numbers and the password hash are in `data/stats.db` (SQLite).
