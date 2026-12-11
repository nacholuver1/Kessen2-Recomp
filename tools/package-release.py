"""Builds the release zip from out/kessen2/Release (SOP §6) and runs the content check over it.

  python -I tools/package-release.py [--out DIR]

Ships only: kessen2.exe, the runtime DLLs, ffmpeg.exe (LGPL build, for --make-ai-movies), resources/ (shaders),
recomplauncher.json, LICENSE, THIRD_PARTY_NOTICES.md, README.md. Never: settings, saves, logs, movies, textures,
hud/ (made from the disc), tools/ (downloaded on the player's PC), dev exes, .lib/.pdb files.
The version comes from CMakeLists.txt (project VERSION). The zip name is the one the updater looks for.
"""
import re
import subprocess
import sys
import zipfile
from pathlib import Path

root = Path(__file__).resolve().parent.parent
rel = root / "out" / "kessen2" / "Release"
out = root / "work" / "release"
if "--out" in sys.argv:
    out = Path(sys.argv[sys.argv.index("--out") + 1])

version = re.search(r"project\(Kessen2PC VERSION ([0-9.]+)", (root / "CMakeLists.txt").read_text()).group(1)
files = [(rel / "kessen2.exe", "kessen2.exe"), (rel / "ffmpeg.exe", "ffmpeg.exe")]
# Explicit inventory: the DLLs the build copied next to the exe (no links), and shader sources only under resources/.
RUNTIME_DLLS = sorted(p for p in rel.glob("*.dll") if not p.is_symlink())
SHADER_EXT = {".h", ".fx", ".hlsl", ".glsl", ".txt", ".json", ".ini"}
files += [(p, p.name) for p in RUNTIME_DLLS]
for p in sorted((rel / "resources").rglob("*")):
    if p.is_symlink():
        sys.exit(f"refusing a link in resources: {p}")
    if p.is_file():
        if p.suffix.lower() not in SHADER_EXT:
            sys.exit(f"unexpected file in resources (not a shader/text file): {p}")
        files.append((p, "resources/" + p.relative_to(rel / "resources").as_posix()))
for name in ("recomplauncher.json", "LICENSE", "THIRD_PARTY_NOTICES.md", "README.md"):
    files.append((root / name, name))

missing = [str(src) for src, _ in files if not src.is_file()]
if missing:
    sys.exit("missing: " + ", ".join(missing))

out.mkdir(parents=True, exist_ok=True)
zip_path = out / f"Kessen2PC-{version}-Windows-x64.zip"
final_path = zip_path
zip_path = out / (final_path.name + ".candidate")   # published under the final name only after the check passes
if zip_path.exists():
    zip_path.unlink()
with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for src, name in files:
        z.write(src, name)
print(f"{zip_path} ({zip_path.stat().st_size / 1e6:.1f} MB, {len(files)} files)")

check = out / f"unpacked-{version}"
if check.exists():
    sys.exit(f"remove {check} first (the check never deletes a folder)")
with zipfile.ZipFile(zip_path) as z:
    z.extractall(check)
import os
big = [n for _, n in files if "/" not in n and n.endswith((".exe", ".dll"))
       and (rel / n).stat().st_size > 5 * 1024 * 1024]
env = dict(os.environ, K2_RELEASE_BIG=" ".join(big))
print("allowed above 5 MB:", ", ".join(big))
r = subprocess.run(["sh", str(root / "tools" / "content-check.sh"), str(check)], env=env)
if r.returncode == 0:
    if final_path.exists():
        final_path.unlink()
    zip_path.rename(final_path)
    print(f"published {final_path}")
else:
    print(f"BLOCKED: kept as {zip_path}, not published")
sys.exit(r.returncode)
