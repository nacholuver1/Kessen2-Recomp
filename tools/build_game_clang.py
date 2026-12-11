#!/usr/bin/env python3
"""Compile the generated game code (resident, overlay sets, audit set) with clang into static libs.

Step 1 of docs/first-start-build.md. Same sources, headers and defines as the MSVC Release build: no runtime header change.
usage: build_game_clang.py [--clang PATH] [--jobs N] [--opt O2] [--march x86-64-v2] [--generated DIR] [--out DIR]
Always a full build of every set into a fresh object folder (no reuse: a stale object would mix builds). Output:
OUT/k2_generated.lib (resident), OUT/k2_ovl_NNN.lib, OUT/k2_audit.lib and OUT/BUILD.txt (flags and the SHA-256 of the
two registrars, which CMake checks against K2_GENERATED_DIR before linking). Game code stays local (out/ is gitignored).
Only the MSVC Release configuration (/MD, NDEBUG, PS2X_ENABLE_RUNTIME_LOGS=ON, PS2X_ENABLE_IOP_RPC_TRACE=ON) may link these.
"""
import argparse, glob, hashlib, os, shutil, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CS = r"D:\Crimson Skies - High Road to Revenge\dist\CrimsonSkiesRecomp-1.11.0-win64\compiler"
# Must match the MSVC Release defines of k2_generated (CMakeLists.txt checks the two options).
DEFS = ["-DNDEBUG", "-DWIN32", "-D_WINDOWS", "-DPS2_RUNTIME_LOGS=1", "-DPS2X_ENABLE_IOP_RPC_TRACE=1",
        "-DPLATFORM_DESKTOP", "-DGRAPHICS_API_OPENGL_33"]
BATCH = 64
TMP = ".tmp%d" % os.getpid()  # per process: an orphaned clang from a killed run never shares a temp path


def sets(gen):
    out = {"resident": (sorted(glob.glob(os.path.join(glob.escape(gen), "*.cpp"))), [gen], "k2_generated")}
    for d in sorted(glob.glob(os.path.join(glob.escape(gen), "ovl", "[0-9][0-9][0-9]"))):
        t = os.path.basename(d)
        out[t] = (sorted(glob.glob(os.path.join(glob.escape(d), "*.cpp"))), [d], "k2_ovl_" + t)
    aud = sorted(glob.glob(os.path.join(glob.escape(gen), "audit", "*.cpp")))
    if aud:
        out["audit"] = (aud, [os.path.join(gen, "audit")], "k2_audit")
    return out


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def inputs_digest(gen):
    """SHA-256 over every generated source and header (path and content), to catch a regeneration during the build."""
    h = hashlib.sha256()
    for root, dirs, files in os.walk(gen):
        dirs.sort()
        for n in sorted(files):
            if n.lower().endswith((".cpp", ".h")):
                f = os.path.join(root, n)
                h.update(os.path.relpath(f, gen).encode())
                h.update(sha256(f).encode())
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--clang", default=os.path.join(CS, "clang.exe"))
    ap.add_argument("--lld", default=os.path.join(CS, "lld-link.exe"))
    ap.add_argument("--jobs", type=int, default=8)
    ap.add_argument("--opt", default="O2")
    ap.add_argument("--march", default="x86-64-v2")
    # Clang's own headers (<immintrin.h> etc.): without them clang falls back to MSVC's intrin.h, which leaves every
    # _mm_* call an unresolved external. Must match the clang version (LLVM 21/19 header sets do not compile).
    ap.add_argument("--resource-dir", default=os.path.join(ROOT, "work", "s1", "clang-res"))
    ap.add_argument("--generated", default=os.path.join(ROOT, "generated"))
    ap.add_argument("--out", default=os.path.join(ROOT, "out", "clang-game"))
    a = ap.parse_args()
    gen = os.path.abspath(a.generated)
    inc = [gen, os.path.join(ROOT, r"external\PS2Recomp\ps2xRuntime\include"),
           os.path.join(ROOT, r"external\PS2Recomp\ps2xRuntime\src\lib\Kernel"),
           os.path.join(ROOT, r"external\PS2Recomp\ps2xIOP\include")]
    if not os.path.isdir(os.path.join(a.resource_dir, "include")):
        sys.exit("no clang resource headers in " + a.resource_dir)
    # --target and -fno-strict-aliasing are pinned so another clang.exe keeps the baseline (MSVC does no type-based
    # alias analysis; this clang already passes -relaxed-aliasing for the msvc target). -ffp-contract=off: no FMA
    # contraction, matching MSVC /fp:precise results.
    flags = ["--target=x86_64-pc-windows-msvc", "-resource-dir", a.resource_dir,
             "-include", os.path.join(ROOT, "app", "clang_abi_shim.h"), "-std=c++20", "-" + a.opt,
             "-march=" + a.march, "-ffp-contract=off", "-fno-strict-aliasing", "-fms-runtime-lib=dll", "-w"] + DEFS
    os.makedirs(a.out, exist_ok=True)
    # One writer per output folder: the lock file is created exclusively and removed at the end.
    # The OS holds the lock (released when the process ends, even when it is killed).
    import msvcrt
    lockf = open(os.path.join(a.out, "BUILD.lock"), "a+")
    try:
        msvcrt.locking(lockf.fileno(), msvcrt.LK_NBLCK, 1)
    except OSError:
        sys.exit("another build is writing %s" % a.out)
    build(a, gen, inc, flags)


def build(a, gen, inc, flags):
    stamp = os.path.join(a.out, "BUILD.txt")
    if os.path.exists(stamp):
        os.remove(stamp)  # first: no stamp while the folder is half built, so CMake refuses to link it
    before = inputs_digest(gen)
    regs = (sha256(os.path.join(gen, "register_functions.cpp")), sha256(os.path.join(gen, "ovl", "overlay_registry.cpp")))
    if inputs_digest(gen) != before:  # the registrar hashes must belong to the digested tree
        sys.exit("generated sources are changing: run it again when the regeneration is done")
    allsets = sets(gen)
    objroot = os.path.join(a.out, "obj")
    if os.path.isdir(objroot):
        shutil.rmtree(objroot)
    jobs, libs = [], {}
    for s, (files, extra, lib) in allsets.items():
        od = os.path.join(objroot, s)
        os.makedirs(od)
        objs = []
        for b in range(0, len(files), BATCH):
            i = b // BATCH
            src = os.path.join(od, "batch%04d.cpp" % i)
            obj = os.path.join(od, "batch%04d.obj" % i)
            with open(src, "w", encoding="utf-8") as f:
                f.write("".join('#include "%s"\n' % x.replace("\\", "/") for x in files[b:b + BATCH]))
            objs.append(obj)
            jobs.append((s, i, obj, [a.clang] + flags + ["-c", src, "-o", obj + TMP] + ["-I" + x for x in extra + inc]))
        libs[s] = (lib, objs)
    print("[clang-game] %d batches, %d jobs, %s" % (len(jobs), a.jobs, " ".join(flags)), flush=True)
    t0 = time.time()
    failed, done = [], [0]

    def run(j):
        s, i, obj, cmd = j
        p = subprocess.run(cmd, capture_output=True, text=True, creationflags=0x00004000)  # BELOW_NORMAL priority
        done[0] += 1
        if p.returncode:
            failed.append((s, i))
            print("FAIL %s batch %d\n%s" % (s, i, p.stderr[:2000]), flush=True)
        else:
            os.replace(obj + TMP, obj)
            if done[0] % 50 == 0:
                print("[clang-game] %d/%d %.0fs" % (done[0], len(jobs), time.time() - t0), flush=True)

    with ThreadPoolExecutor(a.jobs) as ex:
        list(ex.map(run, jobs))
    if failed:
        sys.exit("%d batches failed" % len(failed))
    for s, (lib, objs) in libs.items():
        out = os.path.join(a.out, lib + ".lib")
        with tempfile.NamedTemporaryFile("w", encoding="utf-8", suffix=".rsp", delete=False, dir=a.out) as rsp:
            rsp.write("\n".join('"%s"' % o for o in objs))
        try:
            p = subprocess.run([a.lld, "/lib", "/out:" + out + TMP, "@" + rsp.name], capture_output=True, text=True)
        finally:
            os.remove(rsp.name)
        if p.returncode:
            sys.exit("lib %s failed: %s" % (lib, p.stdout + p.stderr))
        os.replace(out + TMP, out)
    if inputs_digest(gen) != before:
        sys.exit("generated sources changed during the build: run it again")
    with open(stamp + ".tmp", "w", encoding="utf-8") as f:
        f.write("generated=%s\ninputs=%s\nregister_functions=%s\noverlay_registry=%s\nflags=%s\nclang=%s\nseconds=%.0f\n" % (
            gen.replace("\\", "/"), before, regs[0], regs[1], " ".join(flags), a.clang, time.time() - t0))
    os.replace(stamp + ".tmp", stamp)
    print("[clang-game] done in %.0f s, %d libs" % (time.time() - t0, len(libs)))


main()
