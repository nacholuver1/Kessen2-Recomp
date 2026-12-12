"""Fetches the pinned official LLVM release and extracts the files the first-start build ships.

  python -I tools/fetch-llvm.py [--out work/llvm] [--archive FILE]

Source: https://github.com/llvm/llvm-project/releases/tag/llvmorg-23.1.6 (Apache-2.0 WITH LLVM-exception),
the asset clang+llvm-23.1.6-x86_64-pc-windows-msvc.tar.zst, SHA-256 as published by GitHub. The archive is checked
against the pinned digest before anything is read (a mismatch stops with nothing extracted). Needs `pip install
zstandard` (the archive's zstd frame needs a larger decoding window than Windows' own tar allows).

The licence text is fetched separately from the same tag (the binary archive has none) and pinned the same way.
Writes, under --out (default work/llvm):
  clang-dir/clang.exe, clang-dir/lld-link.exe, clang-dir/LLVM-LICENSE.txt   -> tools/package-release.py --clang-dir
  clang-res/include/...  (clang's resource headers, lib/clang/23/include)    -> tools/package-release.py --resource-dir
and prints the SHA-256 of each extracted file next to the pinned expectation (EXPECTED below), which is what a
release's compiler/ folder must contain. The downloaded archive (276 MB) is kept for re-runs; it is never committed.
"""
import hashlib
import shutil
import subprocess
import sys
import tarfile
from pathlib import Path

root = Path(__file__).resolve().parent.parent
TAG = "llvmorg-23.1.6"
ASSET = "clang+llvm-23.1.6-x86_64-pc-windows-msvc.tar.zst"
URL = f"https://github.com/llvm/llvm-project/releases/download/{TAG}/{ASSET}"
ARCHIVE_SHA256 = "7623f582089983c1cb51030cf1996514b19464e5669099571b399e8543770155"  # GitHub's digest for the asset
LICENSE_URL = f"https://raw.githubusercontent.com/llvm/llvm-project/{TAG}/llvm/LICENSE.TXT"
LICENSE_SHA256 = "8d85c1057d742e597985c7d4e6320b015a9139385cff4cbae06ffc0ebe89afee"
# SHA-256 of the files we ship, from that archive. A first start with exactly these built DLLs byte-identical to the
# developer build (checked 2026-12-12, 317 s).
EXPECTED = {
    "clang.exe": "0d1fb4523a41c8ec722cdb72909a0a8fff1343700125b3f11d5cf83063a4d7e3",
    "lld-link.exe": "89f2d0a22ee690ded87a59c396ab38139dde7efe56a749e6b3ea21490af692ce",
}


def arg(name, default):
    return Path(sys.argv[sys.argv.index(name) + 1]) if name in sys.argv else default


def sha256(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


out = arg("--out", root / "work" / "llvm")
archive = arg("--archive", out / ASSET)
out.mkdir(parents=True, exist_ok=True)

try:
    import zstandard
except ImportError:
    sys.exit("python package 'zstandard' is needed: python -m pip install --user zstandard")

if not archive.is_file():
    print(f"downloading {URL}")
    part = archive.with_suffix(archive.suffix + ".part")
    r = subprocess.run(["curl", "-L", "--fail", "--silent", "--show-error", "--proto", "=https", "--proto-redir", "=https",
                        "-o", str(part), URL])
    if r.returncode != 0:
        sys.exit("download failed")
    part.replace(archive)
got = sha256(archive)
if got != ARCHIVE_SHA256:
    sys.exit(f"{archive} has SHA-256 {got}, expected {ARCHIVE_SHA256}: nothing extracted")
print("archive SHA-256 matches the pinned release digest")

clang_dir, res_dir = out / "clang-dir", out / "clang-res"
for d in (clang_dir, res_dir):
    if d.exists():
        shutil.rmtree(d)
    d.mkdir(parents=True)

WANT = {"bin/clang.exe": clang_dir / "clang.exe", "bin/lld-link.exe": clang_dir / "lld-link.exe"}
found = set()
n_headers = 0
with open(archive, "rb") as f:
    reader = zstandard.ZstdDecompressor(max_window_size=2**31).stream_reader(f)
    with tarfile.open(fileobj=reader, mode="r|") as tf:
        for m in tf:
            if not m.isfile():
                continue
            name = m.name.split("/", 1)[1] if "/" in m.name else m.name  # drop the archive's top folder
            dst = None
            if name in WANT:
                dst = WANT[name]
                found.add(name)
            elif name.startswith("lib/clang/23/include/"):
                dst = res_dir / "include" / name[len("lib/clang/23/include/"):]
                n_headers += 1
            if dst is None:
                continue
            dst.parent.mkdir(parents=True, exist_ok=True)
            with tf.extractfile(m) as src, open(dst, "wb") as o:
                shutil.copyfileobj(src, o)
missing = set(WANT) - found
if missing or n_headers == 0:
    sys.exit(f"the archive lacks {sorted(missing)} or the resource headers ({n_headers}): layout changed?")
print(f"extracted clang.exe, lld-link.exe and {n_headers} resource headers into {out}")

# The binary archive carries no top-level licence file: take the project's own, from the same tag.
lic = clang_dir / "LLVM-LICENSE.txt"
r = subprocess.run(["curl", "-L", "--fail", "--silent", "--show-error", "--proto", "=https", "--proto-redir", "=https",
                    "-o", str(lic), LICENSE_URL])
if r.returncode != 0 or sha256(lic) != LICENSE_SHA256:
    sys.exit(f"the licence text from {LICENSE_URL} could not be fetched or does not match the pinned SHA-256")
print("LLVM-LICENSE.txt matches the pinned SHA-256")

bad = 0
for name in ("clang.exe", "lld-link.exe"):
    h = sha256(clang_dir / name)
    exp = EXPECTED[name]
    state = "pinned: ok" if exp and h == exp else ("NOT PINNED YET" if not exp else "MISMATCH")
    bad += state == "MISMATCH"
    print(f"  {name}  {h}  {state}")
sys.exit(1 if bad else 0)
