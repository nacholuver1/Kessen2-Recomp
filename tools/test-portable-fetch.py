"""Tests for app/portable_fetch.cpp (docs/issue1-plan.md criterion C), run on Windows with the real system tools as the
reference. Build the driver first (see tools/test-portable-fetch.cpp). Usage:
    python tools/test-portable-fetch.py work/issue1/test-portable-fetch.exe work/issue1/pf-scratch [--net]
--net also downloads Real-ESRGAN (45 MB, pinned SHA-256) over https, compares our unzip with Windows' tar, and runs the TLS
negative controls (badssl.com). --zip <file> also unpacks that zip (e.g. the release zip) and compares it with tar."""
import hashlib, os, random, shutil, subprocess, sys, zipfile, stat

exe, scratch = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
net = "--net" in sys.argv
extraZip = sys.argv[sys.argv.index("--zip") + 1] if "--zip" in sys.argv else None
shutil.rmtree(scratch, ignore_errors=True)
os.makedirs(scratch)
fails = 0

def check(name, cond, detail=""):
    global fails
    print(("PASS  " if cond else "FAIL  ") + name + ("" if cond else "  -- " + str(detail)))
    fails += 0 if cond else 1

def run(*args, env=None):
    e = dict(os.environ); e.update(env or {})
    p = subprocess.run([exe, *args], capture_output=True, text=True, env=e)
    return p.returncode, (p.stdout + p.stderr).strip()

def tree(root):
    out = {}
    for d, _, files in os.walk(root):
        for f in files:
            p = os.path.join(d, f)
            out[os.path.relpath(p, root).replace("\\", "/")] = hashlib.sha256(open(p, "rb").read()).hexdigest()
    return out

rnd = random.Random(7)
def blob(n, kind):
    if kind == "text": return (b"Kessen II test line %d\n" * 1) * 0 + b"".join(b"line %d of the test file\n" % i for i in range(n // 20))
    if kind == "random": return bytes(rnd.getrandbits(8) for _ in range(n))
    return bytes([i % 7 for i in range(n)])

# 1. well-formed archives: deflate (several levels), stored, empty file, nested dirs, a name with space and umlaut
z = os.path.join(scratch, "good.zip")
with zipfile.ZipFile(z, "w") as zf:
    for lvl in (1, 6, 9):
        zf.writestr(zipfile.ZipInfo(f"d/level{lvl}.txt"), blob(200000, "text"), zipfile.ZIP_DEFLATED, compresslevel=lvl)
    zf.writestr("stored.bin", blob(5000, "random"), zipfile.ZIP_STORED)
    zf.writestr("random-deflated.bin", blob(70000, "random"), zipfile.ZIP_DEFLATED)
    zf.writestr("runs.bin", blob(300000, "runs"), zipfile.ZIP_DEFLATED)
    zf.writestr("empty.txt", b"")
    zf.writestr("a/b/c/deep file ä.txt", b"hello", zipfile.ZIP_DEFLATED)
    zf.writestr("onebyte", b"x", zipfile.ZIP_DEFLATED)
    zf.writestr("emptydir/", b"")
want = {}
with zipfile.ZipFile(z) as zf:
    for n in zf.namelist():
        if not n.endswith("/"): want[n] = hashlib.sha256(zf.read(n)).hexdigest()
rc, out = run("unzip", z, os.path.join(scratch, "good"))
check("unzip well-formed archive: exit 0", rc == 0, out)
check("unzip: every file byte-identical to Python's zipfile", tree(os.path.join(scratch, "good")) == want)
check("unzip: empty directory entry created", os.path.isdir(os.path.join(scratch, "good", "emptydir")))

# 2. hostile / damaged archives: refused, nothing outside the folder
def bad(name, build, expect):
    zp = os.path.join(scratch, name + ".zip"); dest = os.path.join(scratch, name + "-out")
    build(zp)
    rc, out = run("unzip", zp, dest)
    check(f"refused: {name}", rc == 1 and expect in out, out)
def mk(entries):
    def b(zp):
        with zipfile.ZipFile(zp, "w") as zf:
            for n, d in entries: zf.writestr(n, d)
    return b
bad("dotdot", mk([("../evil.txt", b"x")]), "unsafe path")
bad("nested-dotdot", mk([("a/../../evil.txt", b"x")]), "unsafe path")
bad("absolute", mk([("/evil.txt", b"x")]), "unsafe path")
bad("drive", mk([("C:/evil.txt", b"x")]), "unsafe path")
bad("backslash-dotdot", mk([("a\\..\\..\\evil.txt", b"x")]), "unsafe path")
bad("device-name", mk([("con.txt", b"x")]), "unsafe path")
bad("stream", mk([("file.txt:hidden", b"x")]), "unsafe path")
def symlink(zp):
    with zipfile.ZipFile(zp, "w") as zf:
        i = zipfile.ZipInfo("link"); i.create_system = 3; i.external_attr = (stat.S_IFLNK | 0o777) << 16
        zf.writestr(i, "../../target")
bad("symlink", symlink, "link")
def flip(zp):
    with zipfile.ZipFile(zp, "w", zipfile.ZIP_DEFLATED) as zf: zf.writestr("f.txt", blob(50000, "text"))
    raw = bytearray(open(zp, "rb").read()); raw[60] ^= 0xFF; open(zp, "wb").write(raw)
bad("corrupt-data", flip, "damaged")
def trunc(zp):
    with zipfile.ZipFile(zp, "w", zipfile.ZIP_DEFLATED) as zf: zf.writestr("f.txt", blob(50000, "text"))
    raw = open(zp, "rb").read(); open(zp, "wb").write(raw[:len(raw) // 2])
bad("truncated", trunc, "zip")
bad("not-a-zip", lambda zp: open(zp, "wb").write(b"hello" * 100), "zip")
check("no file escaped the output folders", not any(os.path.exists(os.path.join(scratch, n)) for n in ("evil.txt",)) and
      not os.path.exists(os.path.join(os.path.dirname(scratch), "evil.txt")))

# 2a. a zip comment that contains an end-record signature (Codex round 4) must not hide the real directory
zc = os.path.join(scratch, "comment.zip")
with zipfile.ZipFile(zc, "w") as zf:
    zf.writestr("f.txt", b"hello world"); zf.writestr("g.txt", b"second")
    zf.comment = b"junk PK\x05\x06" + b"\0" * 18 + b" more"
rc, out = run("unzip", zc, os.path.join(scratch, "comment-out"))
check("zip comment holding an end-record signature: unpacked", rc == 0 and
      sorted(os.listdir(os.path.join(scratch, "comment-out"))) == ["f.txt", "g.txt"], out)

# 2b. more refusals and limits
bad("dotdot-device-conin", mk([("CONIN$", b"x")]), "unsafe path")
def encrypted(zp):
    with zipfile.ZipFile(zp, "w") as zf: zf.writestr("f.txt", b"hello world")
    raw = bytearray(open(zp, "rb").read())
    i = raw.find(b"PK\x01\x02"); raw[i + 8] |= 1          # general-purpose flag bit 0 in the central directory
    open(zp, "wb").write(raw)
bad("encrypted", encrypted, "encrypted")
def zip64(zp):
    with zipfile.ZipFile(zp, "w") as zf: zf.writestr("f.txt", b"hello world")
    raw = bytearray(open(zp, "rb").read())
    i = raw.find(b"PK\x01\x02"); raw[i + 24:i + 28] = b"\xff\xff\xff\xff"   # uncompressed size = zip64 marker
    open(zp, "wb").write(raw)
bad("zip64-entry", zip64, "zip64")
def liar(zp):   # declares a smaller size than the data holds
    with zipfile.ZipFile(zp, "w", zipfile.ZIP_STORED) as zf: zf.writestr("f.txt", b"hello world, much longer than declared")
    raw = bytearray(open(zp, "rb").read())
    i = raw.find(b"PK\x01\x02"); raw[i + 24] = 5          # uncompressed size 5, compressed size stays
    open(zp, "wb").write(raw)
bad("size-mismatch", liar, "sizes")
def badname(zp):
    with zipfile.ZipFile(zp, "w") as zf: zf.writestr("ok.txt", b"x")
    raw = bytearray(open(zp, "rb").read())
    raw = raw.replace(b"ok.txt", b"\xff\xfe.txt")        # not UTF-8, in both headers
    open(zp, "wb").write(raw)
zp = os.path.join(scratch, "nonutf8.zip"); badname(zp)
rc, out = run("unzip", zp, os.path.join(scratch, "nonutf8-out"))
check("non-UTF-8 name: a clean error or a clean unpack, never a crash", rc in (0, 1) and "Unhandled" not in out, (rc, out))
mk([("a.txt", b"x" * 1000), ("b.txt", b"y" * 1000)])(os.path.join(scratch, "cap.zip"))
rc, out = run("unzip", os.path.join(scratch, "cap.zip"), os.path.join(scratch, "cap-out"), "1500")
check("total size cap refused", rc == 1 and "allowed size" in out, out)
mk([("dup.txt", b"1"), ("DUP.TXT", b"2")])(os.path.join(scratch, "dup.zip"))
import warnings; warnings.simplefilter("ignore")
rc, out = run("unzip", os.path.join(scratch, "dup.zip"), os.path.join(scratch, "dup-out"))
check("same file twice (case-insensitive) refused", rc == 1 and "twice" in out, out)
os.makedirs(os.path.join(scratch, "notempty")); open(os.path.join(scratch, "notempty", "old.txt"), "w").write("old")
rc, out = run("unzip", z, os.path.join(scratch, "notempty"))
check("a non-empty target folder is refused (nothing overwritten)", rc == 1 and "empty" in out and open(os.path.join(scratch, "notempty", "old.txt")).read() == "old", out)
# a junction in the target folder must not be followed
target = os.path.join(scratch, "elsewhere"); os.makedirs(target)
junc = os.path.join(scratch, "junc-out"); os.makedirs(junc)
subprocess.run(["cmd", "/c", "mklink", "/J", os.path.join(junc, "d"), target], capture_output=True)
# the target must be empty, so a pre-made junction makes it non-empty: refused. A junction made by "d/..." cannot exist in an empty folder.
rc, out = run("unzip", z, junc)
check("a target folder holding a junction is refused", rc == 1 and not os.listdir(target), out)

# 3. download guards (no network needed for these)
PIN = "0" * 64
rc, out = run("get", "http://example.com/x", os.path.join(scratch, "x"), PIN)
check("http:// refused", rc == 1 and "https" in out, out)
rc, out = run("get", "file:///C:/Windows/win.ini", os.path.join(scratch, "x"), PIN)
check("file:// refused without the test switch", rc == 1 and "only https" in out and "checksum" not in out, out)
src = os.path.join(scratch, "src.bin"); open(src, "wb").write(blob(100000, "random"))
good = hashlib.sha256(open(src, "rb").read()).hexdigest()
url = "file:///" + src.replace("\\", "/")
rc, out = run("get", url, os.path.join(scratch, "dl-ok.bin"), good, env={"K2_TEST_URLS": "1"})
check("file:// with the test switch, right SHA-256: accepted", rc == 0 and os.path.exists(os.path.join(scratch, "dl-ok.bin")), out)
rc, out = run("get", url, os.path.join(scratch, "dl-bad.bin"), "0" * 64, env={"K2_TEST_URLS": "1"})
check("wrong SHA-256: refused, nothing left behind", rc == 1 and "checksum" in out and not os.path.exists(os.path.join(scratch, "dl-bad.bin"))
      and not os.path.exists(os.path.join(scratch, "dl-bad.bin.part")), out)
rc, out = run("get", "https://no-such-host.invalid/x", os.path.join(scratch, "x"), PIN)
_rc, _out = run("get", "https://no-such-host.invalid/x", os.path.join(scratch, "x"))
check("pin required for a production download", _rc == 1 and "pin is required" in _out, _out)
check("unreachable host: the stage and cause are named", rc == 1 and "no-such-host.invalid" in out, out)

if net:
    url = "https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/realesrgan-ncnn-vulkan-20220424-windows.zip"
    pin = "abc02804e17982a3be33675e4d471e91ea374e65b70167abc09e31acb412802d"
    zp = os.path.join(scratch, "esrgan.zip")
    rc, out = run("get", url, zp, pin)
    check("https download with redirect, certificate check on, pinned SHA-256", rc == 0, out)
    rc2, out2 = run("get", url, os.path.join(scratch, "esrgan-bad.zip"), "1" * 64)
    check("https download with a wrong pin is refused", rc2 == 1 and not os.path.exists(os.path.join(scratch, "esrgan-bad.zip")), out2)
    if rc == 0:
        rc, out = run("unzip", zp, os.path.join(scratch, "esrgan-ours"))
        check("unzip the real Real-ESRGAN archive", rc == 0, out)
        ref = os.path.join(scratch, "esrgan-tar"); os.makedirs(ref)
        subprocess.run([os.path.join(os.environ["SystemRoot"], "System32", "tar.exe"), "-xf", zp, "-C", ref], check=True)
        check("identical to Windows' tar -xf (names and SHA-256 of every file)", tree(ref) == tree(os.path.join(scratch, "esrgan-ours")))

    # TLS negative controls: a download that works proves nothing about the certificate check being on.
    for name, host in (("expired certificate", "expired.badssl.com"), ("wrong host name", "wrong.host.badssl.com"),
                       ("self-signed certificate", "self-signed.badssl.com"), ("untrusted root", "untrusted-root.badssl.com")):
        rc, out = run("get", "https://" + host + "/", os.path.join(scratch, "tls-" + host), PIN)
        for _ in range(2):   # badssl.com is sometimes slow: a timeout says nothing about the certificate check, so try again
            if "timed out" not in out: break
            rc, out = run("get", "https://" + host + "/", os.path.join(scratch, "tls-" + host), PIN)
        check("TLS control refused: " + name, rc == 1 and "TLS" in out and not os.path.exists(os.path.join(scratch, "tls-" + host)), out)
    # The redirect points at a local HTTP server: if the client followed it, the server would see a request.
    import http.server, threading
    hits = []
    class H(http.server.BaseHTTPRequestHandler):
        def do_GET(self): hits.append(self.path); self.send_response(200); self.end_headers(); self.wfile.write(b"x")
        def log_message(self, *a): pass
    srv = http.server.HTTPServer(("127.0.0.1", 0), H); threading.Thread(target=srv.serve_forever, daemon=True).start()
    rc, out = run("get", "https://httpbingo.org/redirect-to?url=http://127.0.0.1:%d/downgrade" % srv.server_port, os.path.join(scratch, "redir"), PIN)
    srv.shutdown()
    check("https -> http redirect refused (the local http server saw no request)", rc == 1 and hits == [] and "checksum" not in out
          and not os.path.exists(os.path.join(scratch, "redir")), (rc, hits, out))

if extraZip:
    ours, ref = os.path.join(scratch, "extra-ours"), os.path.join(scratch, "extra-tar"); os.makedirs(ref)
    rc, out = run("unzip", extraZip, ours, str(8 << 30))
    check("unzip " + os.path.basename(extraZip), rc == 0, out)
    subprocess.run([os.path.join(os.environ["SystemRoot"], "System32", "tar.exe"), "-xf", extraZip, "-C", ref], check=True)
    check("identical to Windows' tar -xf (every file's SHA-256)", rc == 0 and tree(ref) == tree(ours))

print("\n%d check(s) FAILED" % fails if fails else "\nall checks passed")
sys.exit(1 if fails else 0)
