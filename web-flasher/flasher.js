// Web installer: sets the original firmware up over Web Bluetooth (Wi-Fi + MQTT server), then sends the
// type-23 update message through an MQTT relay. The monitor downloads the image itself over HTTPS.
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
const TESTED = ["4.8.5"];
const enc = new TextEncoder(), dec = new TextDecoder();
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
let image = null, session = null, busy = false;

// ---- page
function log(s) { $("log").textContent += new Date().toTimeString().slice(0, 8) + " " + s + "\n"; $("log").scrollTop = 1e9; }
function say(s, cls = "") { $("state").textContent = s; $("state").className = cls; log(s); }
function bar(p) { $("bar").firstElementChild.style.width = p + "%"; }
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
  session.mqtt.publish(session.down, JSON.stringify({ type: "23", url: image.url, ota_type: 1 }));
}
function onMessage(text) {
  let m; try { m = JSON.parse(text); } catch { return; }
  const s = session; if (!s || s.finished) return;
  const first = !s.seen; s.seen = Date.now();
  // the original firmware reports about once a minute: still talking long after the last progress = stuck
  if (String(m.type) !== "24" && s.percent >= 95 && s.seen - s.moved > 45000) return stalled();
  if (String(m.type) !== "24") log("monitor: message type " + m.type + (m.sw_version ? ", firmware " + m.sw_version : ""));
  if (m.sw_version && !s.version) {
    s.version = m.sw_version;
    if (!TESTED.includes(m.sw_version) &&
        !confirm(`This monitor runs firmware ${m.sw_version}. The installer was only tested with ${TESTED.join(", ")}. Continue anyway?`)) {
      return finish("Stopped. Nothing was changed on the monitor's firmware.", "bad");
    }
  }
  if (first) say("The monitor is online. Starting the update…");
  if (s.version && !s.tries) order();
  if (String(m.type) === "24") {
    if (m.status === "failed") {
      s.fails++; log("update failed, error " + m.error_code);
      if (s.fails < 3) { say("The download failed. Trying again…"); setTimeout(order, 5000); }
      else finish("The download failed three times. Restart the monitor, then press Send again.", "bad", true);
    } else if (typeof m.percent === "number") {
      s.percent = m.percent; s.moved = Date.now(); bar(m.percent);
      if (m.percent >= 100) finish("Done. The monitor is restarting.", "ok");
      else if (m.percent >= 95) say("Almost done. The monitor restarts by itself in a moment…");
      else say(`Installing: ${m.percent} %. Keep the monitor plugged in.`);
    } else if (m.status === "success") { bar(100); finish("Done. The monitor is restarting.", "ok"); }
  }
}
function finish(text, cls, again) {
  session.finished = true; clearInterval(session.timer); say(text, cls);
  busy = false; ready(); $("retry").hidden = !again;
  if (cls === "ok") { $("done").hidden = false; }
  if (!again) session.mqtt.close();
}
function watch() {
  const s = session, now = Date.now();
  if (s.finished) return;
  if (!s.seen && now - s.start > 300000)
    finish("The monitor didn't come online. Check the Wi-Fi name and password, put it in pairing mode again and retry.", "bad");
  else if (!s.seen && now - s.start > 45000 && !s.hinted) {
    s.hinted = true; say("Still waiting. Did the large Wi-Fi icon show before you connected? If not, reload this page and hold the strip first. If it did, restart the monitor and keep this page open.");
  }
  // a monitor that was already set up says nothing we can use until it is asked
  else if (s.seen && !s.tries && now - s.seen > 15000) order();
  else if (s.tries && s.percent === undefined && now - s.last > 15000 && s.tries < 6) order();
  // it never reports 100 %: after the last part it just restarts into the new firmware and goes quiet
  else if (s.percent >= 95) { if (now - s.seen > 75000) { bar(100); finish("Done. The monitor has restarted.", "ok"); } }
  else if (s.moved && now - s.moved > 60000) stalled();
}
function stalled() {
  finish(`The download stopped at ${session.percent} %. Restart the monitor, wait until it is on Wi-Fi and press Send again.`, "bad", true);
}
async function install() {
  busy = true; ready(); $("prog").hidden = false; $("done").hidden = true; $("retry").hidden = true; bar(0);
  if (session) session.mqtt.close();
  session = null;
  try {
    // must come first: Chrome only opens its chooser right after the click
    const device = await navigator.bluetooth.requestDevice({
      filters: [{ namePrefix: "Qingping" }, { services: [SERVICE] }], optionalServices: [SERVICE] });
    log("chosen: " + (device.name || "unnamed device"));
    const rnd = (n) => crypto.getRandomValues(new Uint8Array(n));
    const hex = (b) => [...b].map((x) => x.toString(16).padStart(2, "0")).join("");
    const id = hex(rnd(12)), relay = RELAYS[$("relay").value];
    const s = { relay, id: "am" + id, user: id, key: hex(rnd(6)), token: rnd(16), down: `aml/${id}/d`, up: `aml/${id}/u`,
                ssid: $("ssid").value, pass: $("pass").value, tries: 0, fails: 0, start: Date.now() };
    say("Connecting to the relay server…");
    s.mqtt = new Mqtt(relay.ws, onMessage);
    s.mqtt.onclose = async () => {   // a dropped browser connection doesn't stop the monitor's download
      for (let i = 0; i < 10 && !s.finished; i++) {
        log("relay connection lost, reconnecting"); await sleep(2000);
        try { await s.mqtt.open("pg" + hex(rnd(6)), s.up, s.user); return; } catch (e) { log(e.message); }
      }
    };
    const reopen = s.mqtt.onclose; s.mqtt.onclose = null;
    await s.mqtt.open("pg" + hex(rnd(6)), s.up, s.user);
    s.mqtt.onclose = reopen;
    session = s;
    await provision(device, s);
    s.pass = ""; s.start = Date.now();
    if (!s.seen) say("Waiting for the monitor to join your Wi-Fi…");
    s.timer = setInterval(watch, 1000);
  } catch (e) {
    if (session) { session.finished = true; session.mqtt.close(); }
    busy = false; ready();
    say(e.name === "NotFoundError" ? "No monitor chosen. Is it in pairing mode?" : "Didn't work: " + e.message, "bad");
  }
}
function again() {
  Object.assign(session, { finished: false, fails: 0, tries: 0, percent: undefined, moved: 0, start: Date.now(), seen: Date.now() });
  busy = true; ready(); $("retry").hidden = true; bar(0); say("Sending the update again…");
  order(); session.timer = setInterval(watch, 1000);
}

(async () => {
  $("nobt").hidden = !!navigator.bluetooth;
  // For tests on this computer only: a link to the public page can never swap the firmware or the relay.
  if (["localhost", "127.0.0.1"].includes(location.hostname)) {
    const q = new URLSearchParams(location.search);
    if (q.get("image")) image = { url: q.get("image"), version: "test" };
    if (q.get("ws")) RELAYS.unshift({ name: "test", host: q.get("host"), port: +q.get("port"), ws: q.get("ws") });
  }
  let m = {};
  try { m = await (await fetch("manifest.json", { cache: "no-store" })).json(); } catch { /* reported below */ }
  if (m.relay) {   // the site has its own relay: use only that one
    if (!RELAYS.length || RELAYS[0].name !== "test") RELAYS.splice(0, 9, m.relay);
    $("publicrelay").hidden = true;
  }
  RELAYS.forEach((r, i) => $("relay").add(new Option(r.name, i)));
  for (const id of ["agree", "ssid", "pass"]) $(id).addEventListener("input", ready);
  $("go").onclick = install; $("retry").onclick = again;
  if (!image) {
    try {
      image = { url: new URL(m.file, location.href).href, version: m.version };
      if (image.url.length > 127) throw new Error("image address too long");
    } catch { $("ver").textContent = "The firmware file is missing."; return; }
  }
  const v = $("ver");
  if (/^\d+\.\d+\.\d+$/.test(image.version)) {
    const a = document.createElement("a");
    a.href = "https://github.com/legion1581/qingping-air-monitor-lite-firmware/releases/tag/v" + image.version; a.textContent = "What's new";
    const b = document.createElement("b"); b.textContent = "version " + image.version;
    v.append("This will install ", b, ", the latest release. ", a);
    $("go").textContent = "Connect and install " + image.version;
  } else v.textContent = "Version " + image.version + ".";
  ready();
})();
