// Web installer: sets the original firmware up over Web Bluetooth (Wi-Fi + MQTT server), then sends the
// type-23 update message through an MQTT relay. First for the backup tool (backup-tool/), then for the firmware. The monitor downloads the image itself over HTTPS.
// The image URL must answer directly: the original firmware's updater fails on redirects (tested on
// 4.8.5), so a GitHub release link does not work. It takes URLs of up to 127 characters.
"use strict";
const $ = (id) => document.getElementById(id);
const SERVICE = "22210000-554a-4546-5542-46534450464d";
const RELAYS = [
  { name: "EMQX (broker.emqx.io)", host: "broker.emqx.io", port: 1883, ws: "wss://broker.emqx.io:8084/mqtt" },
  { name: "HiveMQ (broker.hivemq.com)", host: "broker.hivemq.com", port: 1883, ws: "wss://broker.hivemq.com:8884/mqtt" },
  { name: "Mosquitto (test.mosquitto.org)", host: "test.mosquitto.org", port: 1883, ws: "wss://test.mosquitto.org:8081/mqtt" },
];
// Original firmware -> board. The older board has an extra microcontroller, and our firmware can't work on it.
// Both boards call themselves hardware "0001", so only the firmware version tells them apart from outside.
// 4.2.1, 4.3.4 and 4.5.8: https://github.com/ivaschru/anything-to-esphome. 4.8.5: our own unit.
// Anything else is refused. The backup tool then checks the board itself (checkBoard).
const SUPPORTED = ["4.8.5", "4.5.8", "4.3.4"], OTHER_BOARD = /^4\.2\./;
const enc = new TextEncoder(), dec = new TextDecoder();
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
let image = null, session = null, busy = false;

// ---- page
function log(s) { $("log").textContent += new Date().toTimeString().slice(0, 8) + " " + s + "\n"; $("log").scrollTop = 1e9; }
function say(s, cls = "") { $("state").textContent = s; $("state").className = cls; log(s); }
function bar(p) { $("bar").firstElementChild.style.width = p + "%"; }
// Anonymous counts for the site's owner: the step, versions, chip and error code, under a random number per install.
let statUrl = ["localhost", "127.0.0.1"].includes(location.hostname) ? null : "/stat";
const newId = () => [...crypto.getRandomValues(new Uint8Array(6))].map((x) => x.toString(16).padStart(2, "0")).join("");
let run = newId();
function stat(e, more = {}) {
  try { if (statUrl && !localStorage.getItem("nostat")) navigator.sendBeacon(statUrl, JSON.stringify({ s: run, e, ...more })); } catch { /* never in the way of an install */ }
}
function ready() { $("go").disabled = busy || !image || !navigator.bluetooth || !$("agree").checked || !$("ssid").value; }

// ---- MQTT 3.1.1 over WebSocket, QoS 0, only what is needed
class Mqtt {
  constructor(url, onmessage) { this.url = url; this.onmessage = onmessage; this.buf = new Uint8Array(0); }
  static str(s) { const b = enc.encode(s); return [b.length >> 8, b.length & 255, ...b]; }
  send(type, body) {
    const len = []; let n = body.length;
    do { let d = n % 128; n = n >> 7; len.push(n ? d | 128 : d); } while (n);
    this.ws.send(new Uint8Array([type, ...len, ...body]));
  }
  open(id, topic, user) {
    return new Promise((ok, fail) => {
      const t = setTimeout(() => { fail(new Error("the relay server didn't answer")); this.close(); }, 12000);
      const ws = this.ws = new WebSocket(this.url, "mqtt"); ws.binaryType = "arraybuffer";
      ws.onopen = () => this.send(0x10, [...Mqtt.str("MQTT"), 4, 0x82, 0, 60, ...Mqtt.str(id), ...Mqtt.str(user)]);
      ws.onerror = () => { clearTimeout(t); fail(new Error("can't reach the relay server")); };
      ws.onclose = () => { clearInterval(this.ping); clearTimeout(t); if (!this.closed && this.onclose) this.onclose(); fail(new Error("the relay server hung up")); };
      ws.onmessage = (e) => this.feed(new Uint8Array(e.data), (type, body) => {
        if (type === 2) {
          if (body[1]) return fail(new Error("the relay server refused the connection"));
          this.send(0x82, [0, 1, ...Mqtt.str(topic), 0]);
          this.ping = setInterval(() => ws.readyState === 1 && this.send(0xC0, []), 25000);
        } else if (type === 9) {
          clearTimeout(t); body[2] === 0x80 ? fail(new Error("the relay server refused the topic")) : ok();
        } else if (type === 3) {
          const n = body[0] << 8 | body[1]; this.onmessage(dec.decode(body.subarray(2 + n)));
        }
      });
    });
  }
  feed(d, packet) {
    const b = new Uint8Array(this.buf.length + d.length); b.set(this.buf); b.set(d, this.buf.length); this.buf = b;
    for (;;) {
      let n = 0, i = 1, m = 1, c;
      do { if (i >= this.buf.length) return; c = this.buf[i++]; n += (c & 127) * m; m *= 128; } while (c & 128);
      if (this.buf.length < i + n) return;
      const body = this.buf.slice(i, i + n), type = this.buf[0] >> 4;
      this.buf = this.buf.slice(i + n); packet(type, body);
    }
  }
  publish(topic, text) { this.send(0x30, [...Mqtt.str(topic), ...enc.encode(text)]); }
  close() { this.closed = true; clearInterval(this.ping); if (this.ws) this.ws.close(); }
}

// ---- Bluetooth: each command is <len + 1><type><data>, in writes of 20 bytes
async function command(ch, type, data) {
  const d = typeof data === "string" ? enc.encode(data) : data;
  if (d.length > 254) throw new Error("the Wi-Fi name or password is too long");
  const p = new Uint8Array([d.length + 1, type, ...d]);
  for (let i = 0; i < p.length; i += 20) { await ch.writeValueWithoutResponse(p.slice(i, i + 20)); await sleep(50); }
}
async function provision(device, s) {
  say("Connecting over Bluetooth…");
  let gatt;
  for (let n = 1; !gatt; n++) {   // the first attempt often fails: try again before giving up
    try { gatt = await device.gatt.connect(); }
    catch (e) { log("connection attempt " + n + ": " + e.message); if (n >= 6) throw e; await sleep(1000 * n); }
  }
  try {
    const svc = await gatt.getPrimaryService(SERVICE);
    const wifi = await svc.getCharacteristic(0x000d), ctl = await svc.getCharacteristic(0x0001);
    await sleep(1000);
    say("Sending the Wi-Fi and server settings…");
    await command(wifi, 0x01, `"${s.ssid}","${s.pass}"`); await sleep(1000);
    await command(ctl, 0x01, s.token); await command(ctl, 0x02, s.token); await sleep(1000);
    await command(ctl, 0x17, `${s.relay.host} ${s.relay.port} ${s.user} ${s.key}`); await sleep(1000);
    await command(ctl, 0x18, `${s.id} ${s.down} ${s.up}`); await sleep(1500);
  } finally { gatt.disconnect(); }
}

// ---- the install
function order() {
  if (!session || session.finished) return;
  session.tries++; session.last = Date.now();
  log(`update order ${session.tries}`);
  session.mqtt.publish(session.down, JSON.stringify({ type: "23", url: session.phase === "tool" ? image.backup : image.url, ota_type: 1 }));
}
function onMessage(text) {
  let m; try { m = JSON.parse(text); } catch { return; }
  const s = session; if (!s || s.finished) return;
  if (m.type === "backup") return onBackup(m);
  if (s.phase === "backup") {   // the original firmware talks again: either it hasn't restarted yet, or the tool gave up
    if (Date.now() - s.start > 60000) finish("The monitor is back on the original firmware. Press Send again to restart the backup.", "bad", true, "tool-gone");
    return;
  }
  const first = !s.seen; s.seen = Date.now();
  // the original firmware reports about once a minute: still talking long after the last progress = stuck
  if (String(m.type) !== "24" && s.percent >= 95 && s.seen - s.moved > 45000) return stalled();
  if (String(m.type) !== "24") log("monitor: message type " + m.type + (m.sw_version ? ", firmware " + m.sw_version : ""));
  if (m.sw_version && !s.version) {
    s.version = m.sw_version; stat("online", { v: s.version });
    const v = m.sw_version, bad = (why) => { tick("k1", false, `Original firmware ${v}`); finish(why + " Nothing was installed.", "bad", false, "firmware"); };
    if (OTHER_BOARD.test(v)) return bad(`Not supported: firmware ${v} belongs to the older board with an extra microcontroller.`);
    // without the backup tool there is no board check: then only the version we run ourselves
    if (!SUPPORTED.includes(v) || (s.phase !== "tool" && !s.board && v !== "4.8.5")) return bad(`Firmware ${v} is unknown to this installer, so it stops here to be safe.`);
    tick("k1", true, `Original firmware ${v}`);
  }
  if (first) say(s.phase === "tool" ? "The monitor is online. Sending the backup tool…" : "The monitor is online. Starting the install…");
  if (s.version && !s.tries) order();
  if (String(m.type) === "24") {
    if (m.status === "failed") {
      s.fails++; log("update failed, error " + m.error_code);
      if (s.fails < 3) { say("The download failed. Trying again…"); setTimeout(order, 5000); }
      else finish("The download failed three times. Restart the monitor, then press Send again.", "bad", true, "download");
    } else if (typeof m.percent === "number") {
      s.percent = m.percent; s.moved = Date.now(); bar(m.percent);
      if (m.percent >= 100) written();
      else if (m.percent >= 95) say("Almost done. The monitor restarts by itself in a moment…");
      else say(`${s.phase === "tool" ? "Sending the backup tool" : "Installing"}: ${m.percent} %. Keep the monitor plugged in.`);
    } else if (m.status === "success") written();
  }
}
// the download is complete and checked: the monitor restarts into it
function written() {
  bar(100);
  if (session.phase === "install") return finish("Done. The monitor is restarting.", "ok");
  Object.assign(session, { phase: "backup", start: Date.now(), tool: 0 });
  say("The monitor is starting the backup tool…");
}
// ---- the backup tool
// it restarts into the original firmware, which then does the install
const INSTALL_NEXT = '{"type":"backup","cmd":"done","next":"install"}';
function onBackup(m) {
  const s = session;
  if (s.phase === "install") {   // it missed our "done"
    if (!s.tries) s.mqtt.publish(s.down, INSTALL_NEXT);
    return;
  }
  if (m.bye) return finish("Cancelled on the monitor. Nothing was installed, and it returns to the original firmware. To try again, wait a minute and press Send again.", "bad", true, "cancelled");
  if (!/^http:\/\/\d+\.\d+\.\d+\.\d+\/[0-9a-f]{16}\/$/.test(m.url)) return;
  if (!s.tool) { s.phase = "backup"; s.checking = Date.now(); s.board = false; s.got = 0; bar(100); }
  s.tool = Date.now();
  if (!s.board) {
    const verdict = checkBoard(m);
    if (verdict === "wait") {   // one silent part is no proof of another board: the tool keeps asking it
      if (Date.now() - s.checking < 40000) return say(`Checking the board: waiting for the ${missing(m)}…`);
      log(`check failed: i2c ${m.i2c}, rounds ${m.tries}, lines low ${m.low}`);
      s.mqtt.publish(s.down, '{"type":"backup","cmd":"done"}');
      return finish(`The ${missing(m)} didn't answer, so this page can't confirm that your monitor is supported. Nothing was installed, and the monitor returns to the original firmware. Wait a minute, then press Send again. If it fails again, your monitor may have the other board.`, "bad", true, "part-silent");
    }
    if (!verdict) {
      s.mqtt.publish(s.down, '{"type":"backup","cmd":"done"}');
      return finish("This board is not the one the firmware is made for. Nothing was installed. The monitor returns to the original firmware.", "bad", false, "board");
    }
    stat("board", { c: `r${m.rev}p${m.pkg}` });
    say("This monitor is supported. Now save the backup.");
  }
  s.zip = m.url; $("files").hidden = false;
  if (m.got === 3 && !s.saving) saved();   // through the monitor's own page
  allow();
}
function saved() {
  if (session.got === 3) return;
  session.got = 3; stat("backup"); $("f1").textContent = "✅ Backup saved"; $("alt").hidden = true;
  say("Backup saved: cgdn1-backup.zip is in your downloads. Go to step 5."); allow();
}
// Straight from the monitor into this page. An https page may only do that with the browser's
// "local network" permission (Chrome 142 and later). Otherwise: a link to the monitor's own page.
async function save() {
  const s = session, name = "cgdn1-backup.zip";
  if (s.saving) return;
  s.saving = true; $("open").disabled = true; $("alt").hidden = true; bar(0);
  say("Saving the backup. If the browser asks to access your local network, choose Allow.");
  try {
    const r = await fetch(s.zip + name, { targetAddressSpace: "local", cache: "no-store" });
    if (!r.ok) throw new Error("the monitor answered " + r.status);
    s.local = true;
    const total = +r.headers.get("Content-Length"), parts = [], rd = r.body.getReader();
    let n = 0;
    for (let c; !(c = await rd.read()).done;) { parts.push(c.value); n += c.value.length; bar(100 * n / total); }
    if (!total || n !== total) throw new Error("the backup is incomplete");
    const a = document.createElement("a");
    a.href = URL.createObjectURL(new Blob(parts, { type: "application/zip" })); a.download = name; a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 60000);
    if (s === session && !s.finished) saved();
  } catch (e) {
    log("backup: " + e.message);
    if (s === session && !s.finished) {
      $("alt").firstElementChild.href = s.zip; $("alt").hidden = false; bar(100);
      say("This page couldn't fetch the backup. Press the button again and allow local network access, or use the link below it.");
    }
  }
  s.saving = false; $("open").disabled = false;
}
// Install opens only after the board check and the backup
function allow() { const s = session; $("next").disabled = !(s && !s.finished && s.phase === "backup" && s.board && s.got === 3); }
function tick(id, ok, text) { $("checks").hidden = false; $(id).textContent = (ok ? "✅ " : "❌ ") + text; }
function missing(m) {
  const p = [[1, "CO₂ sensor"], [2, "temperature sensor"], [4, "touch strip"]].filter(([b]) => !(m.i2c & b)).map(([, n]) => n);
  return p.length > 1 ? p.slice(0, -1).join(", ") + " and " + p[p.length - 1] : p[0];
}
// true = supported, false = another board, "wait" = everything fits but a part hasn't answered (yet)
function checkBoard(m) {
  const flash = m.flash === 4 && m.parts === 1, direct = m.i2c === 7;
  const chip = Number.isInteger(m.rev) && Number.isInteger(m.pkg), same = m.rev === 1 && m.pkg === 3;
  tick("k2", chip, `Chip ESP32, revision ${m.rev}, package ${m.pkg}` + (chip && !same ? " (not tested yet)" : ""));
  tick("k3", flash, flash ? "Flash 4 MB, expected layout" : "Flash size or layout is different");
  tick("k4", direct, direct ? "Sensors and touch strip answer directly: no extra microcontroller" : `No answer yet from the ${missing(m)}`);
  if (chip && flash && !direct) return "wait";
  session.board = chip && flash && direct &&
    (same || confirm(`The board looks right, but its chip (revision ${m.rev}, package ${m.pkg}) was never tested with this firmware. Continue anyway?`));
  return session.board;
}
function next() {
  const s = session;
  $("next").disabled = true; $("files").hidden = true; $("s5").append($("prog")); bar(0);
  Object.assign(s, { phase: "install", tries: 0, fails: 0, percent: undefined, moved: 0, seen: 0, start: Date.now(), hinted: true });
  s.mqtt.publish(s.down, INSTALL_NEXT); stat("install", { t: image.version });
  say("The monitor restarts for the install…");
}
function finish(text, cls, again, code) {
  cls === "ok" ? stat("done", { t: image.version }) : stat("fail", { r: code });
  session.finished = true; clearInterval(session.timer); say(text, cls);
  busy = false; ready(); $("retry").hidden = !again;
  if (cls === "ok") { $("done").hidden = false; findMonitor(session); }
  if (!again) session.mqtt.close();
}
// The backup tool told us the monitor's address, and the router gives it the same one again. The original
// firmware has no web page, so any answer there is the new firmware. Asking needs the browser's local
// network permission: without it, just offer the link after the time a restart takes.
async function findMonitor(s) {
  const url = s.zip && new URL("/", s.zip).href;
  if (!url) return;
  $("home").href = url; $("found").hidden = false; $("home").hidden = true;
  $("where").textContent = "Waiting for the monitor to start…";
  const t0 = Date.now();
  let up = false;
  while (s === session && Date.now() - t0 < (s.local ? 120000 : 30000)) {
    await sleep(3000);
    if (!s.local) continue;
    try { await fetch(url, { mode: "no-cors", cache: "no-store", targetAddressSpace: "local", signal: AbortSignal.timeout(4000) }); up = true; break; } catch { /* not up yet */ }
  }
  if (s !== session) return;
  $("home").hidden = false; $("where").textContent = `Its address: ${url}` + (up ? "" : ". If it doesn't open, look on the monitor under Settings → Network.");
  if (up) stat("up");
  if (up) say("Done. Your monitor is running the new firmware.", "ok");
}
function watch() {
  const s = session, now = Date.now();
  if (s.finished) return;
  // phones and hidden tabs pause this page: that time doesn't count for the timeouts
  const gap = now - (s.tick || now); s.tick = now;
  if (gap > 5000) for (const k of ["tool", "start", "seen", "moved", "last"]) if (s[k]) s[k] += gap;
  if (s.phase === "backup") {
    if (s.tool ? now - s.tool > 60000 : now - s.start > 180000)
      finish("The backup tool doesn't answer. Hold the touch strip for 7 seconds: the monitor returns to the original firmware. It also does that by itself after 15 minutes. Wait until it is on Wi-Fi, then press Send again.", "bad", true, "tool-silent");
    return;
  }
  if (!s.seen && now - s.start > 300000)
    s.version ? finish("The monitor didn't come back. Restart it, wait until it is on Wi-Fi, then press Send again.", "bad", true, "not-back")
      : finish("The monitor didn't come online. Check the Wi-Fi name and password, put it in pairing mode again and retry.", "bad", false, "never-online");
  else if (!s.seen && now - s.start > 45000 && !s.hinted) {
    s.hinted = true; say("Still waiting. Did the large Wi-Fi icon show before you connected? If not, reload this page and hold the strip first. If it did, restart the monitor and keep this page open.");
  }
  // a monitor that was already set up says nothing we can use until it is asked
  else if (s.seen && !s.tries && now - s.seen > 15000) order();
  else if (s.tries && s.percent === undefined && now - s.last > 15000 && s.tries < 6) order();
  // it never reports 100 %: after the last part it just restarts into the new firmware and goes quiet
  else if (s.percent >= 95) { if (now - s.seen > 75000) written(); }
  else if (s.moved && now - s.moved > 60000) stalled();
}
function stalled() {
  finish(`The download stopped at ${session.percent} %. Restart the monitor, wait until it is on Wi-Fi and press Send again.`, "bad", true, "stalled");
}
async function install() {
  busy = true; ready(); $("prog").hidden = false; $("done").hidden = true; $("found").hidden = true; $("retry").hidden = true; $("files").hidden = true; $("f1").textContent = ""; $("alt").hidden = true; $("open").disabled = false; $("checks").hidden = true; for (const k of ["k1", "k2", "k3", "k4"]) $(k).textContent = ""; $("next").disabled = true; $("s4").append($("prog")); bar(0);
  if (session) session.mqtt.close();
  session = null; run = newId();
  try {
    // must come first: Chrome only opens its chooser right after the click
    const device = await navigator.bluetooth.requestDevice({
      filters: [{ namePrefix: "Qingping" }, { services: [SERVICE] }], optionalServices: [SERVICE] });
    log("chosen: " + (device.name || "unnamed device"));
    const rnd = (n) => crypto.getRandomValues(new Uint8Array(n));
    const hex = (b) => [...b].map((x) => x.toString(16).padStart(2, "0")).join("");
    const id = hex(rnd(12)), relay = RELAYS[$("relay").value];
    const s = { relay, id: "am" + id, user: id, key: hex(rnd(6)), token: rnd(16), down: `aml/${id}/d`, up: `aml/${id}/u`,
                phase: image.backup ? "tool" : "install", ssid: $("ssid").value, pass: $("pass").value, tries: 0, fails: 0, start: Date.now() };
    say("Connecting to the relay server…");
    s.mqtt = new Mqtt(relay.ws, onMessage);
    s.mqtt.onclose = async () => {   // a dropped browser connection doesn't stop the monitor's download
      for (let i = 0; i < 300 && !s.finished; i++) {
        log("relay connection lost, reconnecting"); await sleep(2000);
        try { await s.mqtt.open("pg" + hex(rnd(6)), s.up, s.user); return; } catch (e) { log(e.message); }
      }
    };
    const reopen = s.mqtt.onclose; s.mqtt.onclose = null;
    await s.mqtt.open("pg" + hex(rnd(6)), s.up, s.user);
    s.mqtt.onclose = reopen;
    session = s;
    await provision(device, s); stat("connect");
    s.pass = ""; s.start = Date.now();
    if (!s.seen) say("Waiting for the monitor to join your Wi-Fi…");
    s.timer = setInterval(watch, 1000);
  } catch (e) {
    if (session) { session.finished = true; session.mqtt.close(); }
    busy = false; ready();
    stat("fail", { r: e.name === "NotFoundError" ? "not-chosen" : session ? "bluetooth" : "relay" });
    say(e.name === "NotFoundError" ? "No monitor chosen. Is it in pairing mode?" : "Didn't work: " + e.message, "bad");
  }
}
function again() {
  if (session.phase === "backup") Object.assign(session, { phase: "tool", tool: 0, board: false, got: 0 });
  $("files").hidden = true; $("next").disabled = true; $("f1").textContent = "";
  Object.assign(session, { finished: false, fails: 0, tries: 0, percent: undefined, moved: 0, start: Date.now(), seen: Date.now() });
  busy = true; ready(); $("retry").hidden = true; bar(0); say("Sending it again…");
  order(); session.timer = setInterval(watch, 1000);
}

(async () => {
  $("nobt").hidden = !!navigator.bluetooth;
  $("eye").onclick = () => {
    const show = $("pass").type === "password";
    $("pass").type = show ? "text" : "password"; $("eye").textContent = show ? "Hide" : "Show";
    $("eye").setAttribute("aria-pressed", show); $("eye").setAttribute("aria-label", show ? "Hide password" : "Show password");
  };
  // For tests on this computer only: a link to the public page can never swap the firmware or the relay.
  if (["localhost", "127.0.0.1"].includes(location.hostname)) {
    const q = new URLSearchParams(location.search);
    if (q.get("image")) image = { url: q.get("image"), version: "test", backup: q.get("backup") };
    statUrl = q.get("stat");
    if (q.get("ws")) RELAYS.unshift({ name: "test", host: q.get("host"), port: +q.get("port"), ws: q.get("ws") });
  }
  stat("open");
  let m = {};
  try { m = await (await fetch("manifest.json", { cache: "no-store" })).json(); } catch { /* reported below */ }
  if (m.relay) {   // the site has its own relay: use only that one
    if (!RELAYS.length || RELAYS[0].name !== "test") RELAYS.splice(0, 9, m.relay);
    $("publicrelay").hidden = true;
  }
  RELAYS.forEach((r, i) => $("relay").add(new Option(r.name, i)));
  for (const id of ["agree", "ssid", "pass"]) $(id).addEventListener("input", ready);
  $("go").onclick = install; $("retry").onclick = again; $("next").onclick = next; $("open").onclick = save;
  if (!image) {
    try {
      image = { url: new URL(m.file, location.href).href, version: m.version, backup: m.backup && new URL(m.backup, location.href).href };
      if (image.url.length > 127) throw new Error("image address too long");
    } catch { $("ver").textContent = "The firmware file is missing."; return; }
  }
  const v = $("ver");
  if (/^\d+\.\d+\.\d+$/.test(image.version)) {
    const a = document.createElement("a");
    a.href = "https://github.com/legion1581/qingping-air-monitor-lite-firmware/releases/tag/v" + image.version; a.textContent = "What's new";
    const b = document.createElement("b"); b.textContent = "version " + image.version;
    v.append("This will install ", b, ", the latest release. ", a);
    $("next").textContent = "Install " + image.version;
  } else v.textContent = "Version " + image.version + ".";
  if (!image.backup) $("go").textContent = "Connect and install " + image.version;
  ready();
})();
