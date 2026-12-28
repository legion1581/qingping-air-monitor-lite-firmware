"""Anonymous install counts for the web installer: POST /stat, and the /admin page behind a password (set it with
"stats.py passwd" on standard input; that also logs everyone out). It stores no addresses, hardware ids or network names: only the step, versions, chip and browser type."""
import hashlib, hmac, http.server, json, os, re, secrets, socket, sqlite3, sys, threading, time, urllib.request

DB, LOG, SITE = os.environ.get("DB", "/data/stats.db"), os.environ.get("DLLOG", "/log/downloads.log"), os.environ.get("SITE", "/site")
RELAY = os.environ.get("RELAY", "relay:1883")
GH = os.environ.get("GH", "https://api.github.com/repos/legion1581/qingping-air-monitor-lite-firmware/releases?per_page=100")
HERE = os.path.dirname(os.path.abspath(__file__))
STEPS = ("open", "connect", "online", "board", "backup", "install", "done", "up", "fail")
VER, SID = re.compile(r"\d{1,3}\.\d{1,3}\.\d{1,3}(_\d{1,4})?"), re.compile(r"[0-9a-f]{12}")
CHIP, WHY = re.compile(r"r\d{1,3}p\d{1,2}"), re.compile(r"[a-z-]{1,24}")
MAX_ROWS, PER_MINUTE = 500_000, 300
SESSION, TRIES, WINDOW, MIN_PW = 30 * 86400, 10, 900, 10
lock, recent = threading.Lock(), []
pwlock, tries = threading.Lock(), {}   # wrong passwords per address: in memory only, for 15 minutes

def db():
    c = sqlite3.connect(DB, timeout=10); c.row_factory = sqlite3.Row; return c

def init():
    with db() as c:
        c.executescript("""PRAGMA journal_mode=WAL;
        CREATE TABLE IF NOT EXISTS ev(ts INTEGER, sid TEXT, e TEXT, v TEXT, t TEXT, c TEXT, r TEXT, b TEXT);
        CREATE INDEX IF NOT EXISTS ev_ts ON ev(ts); CREATE INDEX IF NOT EXISTS ev_sid ON ev(sid);
        CREATE TABLE IF NOT EXISTS dl(ts INTEGER, file TEXT, ok INTEGER);
        CREATE TABLE IF NOT EXISTS gh(tag TEXT, file TEXT, n INTEGER, seen INTEGER, PRIMARY KEY(tag, file));
        CREATE TABLE IF NOT EXISTS sess(h TEXT PRIMARY KEY, exp INTEGER);
        CREATE TABLE IF NOT EXISTS kv(k TEXT PRIMARY KEY, v TEXT);""")
        c.execute("INSERT OR IGNORE INTO kv VALUES('since',?)", (str(int(time.time())),))

def scrypt(pw, salt): return hashlib.scrypt(pw.encode(), salt=salt, n=16384, r=8, p=1).hex()

def set_password(pw):
    salt = secrets.token_bytes(16)
    with db() as c:
        c.execute("INSERT OR REPLACE INTO kv VALUES('pw',?)", (salt.hex() + ":" + scrypt(pw, salt),)); c.execute("DELETE FROM sess")

def check_password(pw, who):
    """True, False, or None after too many wrong ones"""
    with pwlock:   # one at a time: each check takes 16 MB
        now = time.time()
        for k in [k for k, v in tries.items() if v[0] < now - WINDOW]: del tries[k]
        t = tries.setdefault(who, [now, 0])
        if t[1] >= TRIES: return None
        with db() as c: row = c.execute("SELECT v FROM kv WHERE k='pw'").fetchone()
        if row:
            salt, want = row[0].split(":")
            if hmac.compare_digest(scrypt(pw, bytes.fromhex(salt)), want): tries.pop(who, None); return True
        t[1] += 1
        return False

def digest(token): return hashlib.sha256(token.encode()).hexdigest()

def new_session():
    token, now = secrets.token_urlsafe(32), int(time.time())
    with db() as c: c.execute("DELETE FROM sess WHERE exp<?", (now,)); c.execute("INSERT INTO sess VALUES(?,?)", (digest(token), now + SESSION))
    return token

def browser(ua):
    n = next((n for k, n in (("Edg", "Edge"), ("OPR/", "Opera"), ("SamsungBrowser", "Samsung"), ("Firefox/", "Firefox"), ("CriOS", "Chrome"),
                             ("Chrome/", "Chrome"), ("Safari/", "Safari")) if k in ua), "Other")
    o = next((n for k, n in (("Android", "Android"), ("iPhone", "iOS"), ("iPad", "iOS"), ("CrOS", "ChromeOS"), ("Windows", "Windows"),
                             ("Macintosh", "macOS"), ("Linux", "Linux")) if k in ua), "other")
    return f"{n}, {o}"

def add(raw, ua):
    m = json.loads(raw)
    ok = lambda k, rx: m[k] if isinstance(m.get(k), str) and rx.fullmatch(m[k]) else None
    sid, e = ok("s", SID), m.get("e")
    if not sid or e not in STEPS: return False
    now = time.time()
    with lock:
        recent[:] = [t for t in recent if t > now - 60]
        if len(recent) >= PER_MINUTE: return False
        recent.append(now)
        with db() as c:
            if (c.execute("SELECT max(rowid) FROM ev").fetchone()[0] or 0) >= MAX_ROWS: return False
            c.execute("INSERT INTO ev VALUES(?,?,?,?,?,?,?,?)", (int(now), sid, e, ok("v", VER), ok("t", VER), ok("c", CHIP), ok("r", WHY), browser(ua)))
    return True

def downloads():
    """nginx writes one line per finished GET of a .bin: time status sent length uri"""
    pos = 0
    while True:
        try:
            with open(LOG, "r+") as f:
                f.seek(0, 2); end = f.tell()
                with db() as c:
                    row = c.execute("SELECT v FROM kv WHERE k='pos'").fetchone(); pos = int(row[0]) if row else 0
                    if pos > end: pos = 0
                    f.seek(pos); text = f.read(1_000_000); text = text[:text.rfind("\n") + 1]
                    for line in text.splitlines():
                        p = line.split(" ")
                        if len(p) == 5 and p[1] == "200" and re.fullmatch(r"/[\w.-]{1,60}\.bin", p[4]):
                            c.execute("INSERT INTO dl VALUES(?,?,?)", (int(float(p[0])), p[4][1:], int(p[2] == p[3])))
                    pos += len(text)
                    if pos > 2_000_000 and pos == end: f.truncate(0); pos = 0
                    c.execute("INSERT OR REPLACE INTO kv VALUES('pos',?)", (str(pos),))
        except Exception as x: print("downloads:", x, flush=True)
        time.sleep(10)

def github():
    while True:
        try:
            with urllib.request.urlopen(urllib.request.Request(GH, headers={"User-Agent": "installer-stats"}), timeout=30) as r: rel = json.load(r)
            with db() as c:
                for x in rel:
                    for a in x["assets"]:
                        c.execute("INSERT OR REPLACE INTO gh VALUES(?,?,?,?)", (x["tag_name"], a["name"], a["download_count"], int(time.time())))
                if rel: c.execute("INSERT OR REPLACE INTO kv VALUES('latest',?)", (rel[0]["tag_name"].lstrip("v"),))
        except Exception as x: print("github:", x, flush=True)
        time.sleep(1800)

def count(items):
    d = {}
    for i in items: d[i] = d.get(i, 0) + 1
    return sorted(d.items(), key=lambda x: -x[1])

def data(days):
    now = int(time.time()); t0 = now - days * 86400 if days else 0
    with db() as c:
        kv = dict(c.execute("SELECT k,v FROM kv").fetchall())
        ev = c.execute("SELECT * FROM ev WHERE ts>=? ORDER BY ts, rowid", (t0,)).fetchall()
        dl = c.execute("SELECT * FROM dl WHERE ts>=?", (t0,)).fetchall()
        gh = c.execute("SELECT * FROM gh ORDER BY tag DESC, n DESC").fetchall()
    runs, opens, early = {}, [], []
    for r in ev:
        if r["e"] == "open": opens.append(r); continue
        s = runs.setdefault(r["sid"], {"start": r["ts"], "steps": set(), "v": None, "t": None, "c": None, "r": None, "b": r["b"], "last": r["ts"]})
        s["last"] = r["ts"]; s["steps"].add(r["e"]); s["end"] = r["e"]
        for k in "vtc": s[k] = r[k] or s[k]
        s["r"] = r["r"] if r["e"] == "fail" else None
    early = [s for s in runs.values() if "connect" not in s["steps"]]
    runs = [s for s in runs.values() if "connect" in s["steps"]]
    for s in runs:
        S = s["steps"]
        s["state"] = "installed" if S & {"done", "up"} else ("refused" if s["r"] in ("firmware", "board") else "failed") if s["end"] == "fail" \
            else "running" if now - s["last"] < 1200 else "left"
    n = lambda f: sum(1 for s in runs if f(s))
    has = lambda *k: n(lambda s: s["steps"] & set(k))
    day = lambda ts: time.strftime("%Y-%m-%d", time.gmtime(ts))
    first = max(t0, int(kv["since"])) if days else int(kv["since"])
    daily = {day(t): [0, 0, 0, 0] for t in range(first - first % 86400, now + 1, 86400)}
    for o in opens: daily.setdefault(day(o["ts"]), [0] * 4)[0] += 1
    for s in runs:
        d = daily.setdefault(day(s["start"]), [0] * 4); d[1] += 1; d[2] += bool(s["steps"] & {"backup"}); d[3] += s["state"] == "installed"
    by = {}
    for s in runs:
        d = by.setdefault(s["v"] or "not reported", {"n": 0, "installed": 0, "refused": 0, "failed": 0, "left": 0, "running": 0}); d["n"] += 1; d[s["state"]] += 1
    files = {}
    for d in dl: f = files.setdefault(d["file"], [0, 0]); f[0 if d["ok"] else 1] += 1
    try: m = json.load(open(SITE + "/manifest.json"))
    except Exception: m = {}
    try: h, p = RELAY.split(":"); socket.create_connection((h, int(p)), 2).close(); relay = True
    except OSError: relay = False
    return {"now": now, "since": int(kv["since"]), "offering": m.get("version"), "tool": m.get("backup"), "latest": kv.get("latest"), "relay": relay,
            "totals": {"opens": len(opens), "connected": len(runs), "backups": has("backup"), "installed": n(lambda s: s["state"] == "installed"),
                       "failed": n(lambda s: s["state"] == "failed"), "refused": n(lambda s: s["state"] == "refused")},
            "funnel": [["Connected over Bluetooth", len(runs)], ["Came online", has("online")], ["Board check passed", has("board")],
                       ["Backup saved", has("backup")], ["Install started", has("install")], ["Installed", n(lambda s: s["state"] == "installed")]],
            "daily": [[k, *v] for k, v in sorted(daily.items())], "original": sorted(by.items(), key=lambda x: -x[1]["n"]),
            "target": count(s["t"] or "?" for s in runs if s["state"] == "installed"), "chips": count(s["c"] for s in runs if s["c"]),
            "why": count(s["r"] for s in runs + early if s["r"]), "browsers": count(o["b"] for o in opens),
            "files": sorted(([k, *v] for k, v in files.items()), key=lambda x: -x[1]), "github": [[g["tag"], g["file"], g["n"]] for g in gh],
            "runs": [{k: s[k] for k in ("start", "last", "end", "v", "t", "c", "r", "b", "state")} for s in sorted(runs, key=lambda s: -s["start"])[:50]]}

class H(http.server.BaseHTTPRequestHandler):
    server_version, sys_version = "stats", ""
    timeout = 15
    def log_message(self, *a): pass
    def out(self, code, body=b"", kind="text/plain", cookie=None):
        self.send_response(code); self.send_header("Content-Type", kind); self.send_header("Content-Length", str(len(body)))
        if cookie is not None: self.send_header("Set-Cookie", f"aqm={cookie}; Path=/admin; Max-Age={SESSION if cookie else 0}; HttpOnly; Secure; SameSite=Strict")
        self.send_header("Cache-Control", "no-store"); self.send_header("X-Robots-Tag", "noindex"); self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Content-Security-Policy", "default-src 'self' 'unsafe-inline'; img-src data:; frame-ancestors 'none'"); self.end_headers(); self.wfile.write(body)
    def token(self):
        m = re.search(r"(?:^|;\s*)aqm=([\w-]{43})(?:;|$)", self.headers.get("Cookie", "")); return m[1] if m else ""
    def logged_in(self):
        with db() as c: return bool(c.execute("SELECT 1 FROM sess WHERE h=? AND exp>?", (digest(self.token()), int(time.time()))).fetchone())
    def admin_post(self, n):
        # JSON only: another site can't send that here without permission, which this service never gives
        if not n.isdigit() or int(n) > 1000 or self.headers.get("Content-Type") != "application/json": return self.out(400)
        try:
            m = json.loads(self.rfile.read(int(n))); old, new = m.get("password", ""), m.get("new", "")
            if not (isinstance(old, str) and isinstance(new, str) and len(old) <= 200 and len(new) <= 200): raise ValueError
            old.encode(), new.encode()
        except (ValueError, AttributeError): return self.out(400)
        if self.path == "/admin/logout":
            with db() as c: c.execute("DELETE FROM sess WHERE h=?", (digest(self.token()),))
            return self.out(204, cookie="")
        change = self.path == "/admin/password"
        if change and not self.logged_in(): return self.out(401)
        if change and len(new) < MIN_PW: return self.out(400)
        a = self.headers.get("X-Forwarded-For", "").split(",")[-1].strip() or self.client_address[0]
        good = check_password(old, ":".join(a.split(":")[:4]))
        if not good: return self.out(429 if good is None else 403)
        if change: set_password(new)   # logs every browser out; this one gets a new session
        self.out(204, cookie=new_session())
    def do_POST(self):
        n = self.headers.get("Content-Length", "")
        if self.path in ("/admin/login", "/admin/logout", "/admin/password"): return self.admin_post(n)
        if self.path != "/stat" or not n.isdigit() or int(n) > 300: return self.out(404)
        try: add(self.rfile.read(int(n)), self.headers.get("User-Agent", ""))
        except (ValueError, AttributeError, TypeError): pass
        self.out(204)
    def do_GET(self):
        path, _, q = self.path.partition("?")
        if path == "/admin/": path = "/admin"
        if path not in ("/admin", "/admin/data"): return self.out(404)
        if path == "/admin": return self.out(200, open(HERE + "/admin.html", "rb").read(), "text/html; charset=utf-8")
        if not self.logged_in(): return self.out(401)
        m = re.fullmatch(r"days=(\d{1,3})", q)
        self.out(200, json.dumps(data(int(m[1]) if m else 0)).encode(), "application/json")

if __name__ == "__main__":
    init()
    if sys.argv[1:] == ["passwd"]:
        pw = sys.stdin.readline().rstrip("\r\n")
        if len(pw) < MIN_PW: sys.exit(f"at least {MIN_PW} characters")
        set_password(pw); print("password set"); sys.exit()
    for f in (downloads, github): threading.Thread(target=f, daemon=True).start()
    http.server.ThreadingHTTPServer(("", int(os.environ.get("PORT", "8000"))), H).serve_forever()
