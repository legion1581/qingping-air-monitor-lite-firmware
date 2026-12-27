# Hosting the web installer

Two small containers: `web` (nginx, the page and the firmware file) and, if wanted, `relay` (Mosquitto, only for installs).

    /opt/aqm-lite/   docker-compose.yml  nginx.conf  mosquitto.conf  acl
    /opt/aqm-lite/site/   index.html  flasher.js  manifest.json  cgdn1-X.Y.Z.ota.bin

    docker compose up -d                     # the page only, on 127.0.0.1:8092
    docker compose --profile relay up -d     # plus the relay: port 1883, WebSocket on 127.0.0.1:8093

The web server in front needs HTTPS, `/` to 8092 and, with the relay, `/mqtt` (WebSocket) to 8093.

`manifest.json`: `{"file": "cgdn1-0.3.24.ota.bin", "version": "0.3.24"}`. With the own relay, add
`"relay": {"name": "…", "host": "HOST", "port": 1883, "ws": "wss://HOST/mqtt"}`; without it the page offers public ones.
The firmware's address must answer directly (no redirect) and be at most 127 characters.
