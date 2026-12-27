#!/usr/bin/env python3
"""Compile the generated game code (resident, overlay sets, audit set) with clang into static libs or game DLLs.

Steps 1 and 2 of docs/first-start-build.md. The game code includes only the slim guest header (ps2_guest_abi.h) and is
compiled freestanding: clang's own resource headers, never MSVC's STL or the Windows SDK.
usage: build_game_clang.py [--mode static|dll] [--clang PATH] [--jobs N] [--opt O2] [--march x86-64-v2]
                           [--generated DIR] [--out DIR]
Always a full build of every set into a fresh object folder (no reuse: a stale object would mix builds). Output:
  static: OUT/k2_generated.lib (resident), OUT/k2_ovl_NNN.lib, OUT/k2_audit.lib, linked by CMake (K2_CLANG_GAME_DIR);
  dll:    OUT/kessen2_game.dll (resident set), OUT/kessen2_overlays.dll (all overlay sets and their registry),
          OUT/kessen2_audit.dll, importing nothing and exporting each set's register function under its own name
          (guest ABI v2; K2_GAME_DLL_DIR); checked here: no imports, no static initialisers, exactly those exports;
and OUT/BUILD.txt (mode, flags and the SHA-256 of the two registrars, which CMake checks against K2_GENERATED_DIR).
Game code stays local (out/ is gitignored).
"""
import argparse, glob, hashlib, os, shutil, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# The pinned official LLVM that the release ships (tools/fetch-llvm.py fills work/llvm).
LLVM = os.path.join(ROOT, "work", "llvm")
CS = os.path.join(LLVM, "clang-dir")
# The MSVC Release defines of k2_generated. The guest header reads none of them; kept so both compilers see the same.
DEFS = ["-DNDEBUG", "-DWIN32", "-D_WINDOWS", "-DPS2_RUNTIME_LOGS=1", "-DPS2X_ENABLE_IOP_RPC_TRACE=1",
        "-DPLATFORM_DESKTOP", "-DGRAPHICS_API_OPENGL_33"]
GUEST = os.path.join(ROOT, "external", "PS2Recomp", "ps2xRuntime", "guest")
APP = os.path.join(ROOT, "app")  # overlay_registry.h, compiled with the registry into kessen2_overlays.dll


def dll_of(s):
    """The DLL a set goes into (guest ABI v2: one DLL for all overlay sets and their registry)."""
    return {"resident": "kessen2_game", "audit": "kessen2_audit"}.get(s, "kessen2_overlays")


def dll_exports(s):
    """{export name: is code} of a set's part of its DLL."""
    if s == "resident":
        return {"k2RegisterResident": True, "k2_guest_probe": True}
    if s == "audit":
        return {"k2RegisterAudit": True}
    if s == "registry":
        return {"k2OverlaySets": False}
    return {"k2RegisterOvl" + s: True}
BATCH = 64
TMP = ".tmp%d" % os.getpid()  # per process: an orphaned clang from a killed run never shares a temp path


def sets(gen, mode="static"):
    # The selftest probe (a guest frame the host throws through) is built with the resident set. In a DLL build the overlay
    # registry is compiled into kessen2_overlays.dll after the sets (in a static build CMake compiles it with MSVC).
    out = {"resident": (sorted(glob.glob(os.path.join(glob.escape(gen), "*.cpp"))) + [os.path.join(GUEST, "ps2_guest_probe.cpp")],
                        [gen], "k2_generated")}
    for d in sorted(glob.glob(os.path.join(glob.escape(gen), "ovl", "[0-9][0-9][0-9]"))):
        t = os.path.basename(d)
        out[t] = (sorted(glob.glob(os.path.join(glob.escape(d), "*.cpp"))), [d], "k2_ovl_" + t)
    if mode == "dll":
        out["registry"] = ([os.path.join(gen, "ovl", "overlay_registry.cpp")], [APP], "k2_overlay_registry")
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


def guest_inputs():
    """The hand-written inputs of a game-code build outside the generated tree: the runtime headers, the guest sources
    and this script (it holds the flags)."""
    # The whole runtime include tree, not a list of the headers the guest side uses today: a helper header added
    # later is covered without editing this list (host-only headers cost only an unneeded rebuild).
    inc = os.path.join(ROOT, "external", "PS2Recomp", "ps2xRuntime", "include")
    files = []
    for root, dirs, names in os.walk(inc, followlinks=True):
        dirs.sort()
        files += [os.path.join(root, n) for n in sorted(names)]
    files += sorted(glob.glob(os.path.join(glob.escape(GUEST), "*")))
    return files + [os.path.abspath(__file__)]


def inputs_digest(gen):
    """SHA-256 over every file of the generated tree and the guest inputs (path and content): what a build was made
    from. CMake compares it with BUILD.txt at configure and on every build (--check-stamp)."""
    h = hashlib.sha256()
    for root, dirs, files in os.walk(gen, followlinks=True):
        dirs.sort()
        for n in sorted(files):  # every file: a generated .cpp may include any of them (.cpp, .h, .json today)
            f = os.path.join(root, n)
            h.update(os.path.relpath(f, gen).encode())
            h.update(sha256(f).encode())
    for f in guest_inputs():
        h.update(os.path.relpath(f, ROOT).replace("\\", "/").encode())
        h.update(sha256(f).encode())
    return h.hexdigest()


def compile_flags(a):
    # --target and -fno-strict-aliasing are pinned so another clang.exe keeps the baseline (MSVC does no type-based
    # alias analysis; this clang already passes -relaxed-aliasing for the msvc target). -ffp-contract=off: no FMA
    # contraction, matching MSVC /fp:precise results.
    # -ffreestanding -nostdlibinc: only clang's resource headers (no MSVC STL, no Windows SDK); the game code needs no C
    # runtime (the guest header maps memcpy, sqrt... to builtins; a DLL links ps2_guest_dll_support.cpp for what clang
    # still emits as calls). -fexceptions: unwind data through game frames, which host exceptions cross (--selftest).
    flags = ["--no-default-config", "--target=x86_64-pc-windows-msvc", "-resource-dir", a.resource_dir, "-ffreestanding", "-nostdlibinc",
             "-fno-math-errno", "-fexceptions", "-fcxx-exceptions", "-std=c++20", "-" + a.opt, "-march=" + a.march,
             "-ffp-contract=off", "-fno-strict-aliasing", "-w"] + DEFS
    return flags + (["-DPS2_GUEST_DLL"] if a.mode == "dll" else ["-fms-runtime-lib=dll"])


def tree_digest(folder):
    """SHA-256 over every file under FOLDER (path and content): clang's resource headers."""
    h = hashlib.sha256()
    for root, dirs, files in os.walk(folder, followlinks=True):
        dirs.sort()
        for n in sorted(files):
            f = os.path.join(root, n)
            h.update(os.path.relpath(f, folder).replace("\\", "/").encode())
            h.update(sha256(f).encode())
    return h.hexdigest()


def toolchain_line(a):
    """The tools a build used: clang.exe's and lld-link.exe's SHA-256 and the resource headers' digest."""
    return "toolchain=clang:%s lld:%s resource:%s" % (sha256(a.clang), sha256(a.lld), tree_digest(a.resource_dir))


# Environment variables that add include directories to clang (or options to lld-link: LINK, _LINK_) behind the flags' back (the fingerprinted trees would
# then not be all it read): removed for every compile.
CLANG_ENV = {k: v for k, v in os.environ.items()
             if k.upper() not in ("CPATH", "C_INCLUDE_PATH", "CPLUS_INCLUDE_PATH", "OBJC_INCLUDE_PATH", "INCLUDE",
                                  "EXTERNAL_INCLUDE", "CCC_OVERRIDE_OPTIONS", "LINK", "_LINK_")}


def expected_outputs(gen, mode):
    """The output file names a complete build of GEN in MODE makes."""
    names = set()
    for s, (_, _, lib) in sets(gen, mode).items():
        names.add((dll_of(s) + ".dll") if mode == "dll" else lib + ".lib")
    return sorted(names)


def check_stamp(folder, gen, a):
    """Exit status for CMake's every-build check: 0 when FOLDER was built in a.mode, with the flags and clang this
    configuration names (the defaults when CMake calls it), from exactly these inputs. Only the pinned defaults are
    accepted by CMake on purpose: an arm built with other flags or another clang is not this build."""
    mode = a.mode
    try:
        with open(os.path.join(folder, "BUILD.txt"), encoding="utf-8") as f:
            stamp = set(f.read().splitlines())
    except OSError:
        print("%s/BUILD.txt missing: run tools/build_game_clang.py --mode %s" % (folder, mode))
        return 1
    if "mode=" + mode not in stamp:
        print("%s was not built with --mode %s" % (folder, mode))
        return 1
    if "flags=" + " ".join(compile_flags(a)) not in stamp or toolchain_line(a) not in stamp:
        print("%s was built with other flags, another clang or other resource headers than the pinned defaults: "
              "run tools/build_game_clang.py --mode %s" % (folder, mode))
        return 1
    if "inputs=" + inputs_digest(gen) not in stamp:
        print("%s was built from other generated code or guest headers: run tools/build_game_clang.py --mode %s"
              % (folder, mode))
        return 1
    outputs = [l[len("output="):] for l in stamp if l.startswith("output=")]
    if sorted(outputs) != expected_outputs(gen, mode):
        print("%s/BUILD.txt does not list exactly the outputs of this generated tree" % folder)
        return 1
    for o in outputs:
        p = os.path.join(folder, o)
        if not os.path.isfile(p) or "output_sha256=%s %s" % (o, sha256(p)) not in stamp:
            print("%s is missing or not the file this build made: run tools/build_game_clang.py --mode %s" % (p, mode))
            return 1
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", choices=("static", "dll"), default="static")
    ap.add_argument("--clang", default=os.path.join(CS, "clang.exe"))
    ap.add_argument("--lld", default=os.path.join(CS, "lld-link.exe"))
    ap.add_argument("--jobs", type=int, default=8)
    ap.add_argument("--opt", default="O2")
    ap.add_argument("--march", default="x86-64-v2")
    # Clang's own headers (<immintrin.h> etc.): without them clang falls back to MSVC's intrin.h, which leaves every
    # _mm_* call an unresolved external. Must match the clang version (LLVM 21/19 header sets do not compile).
    ap.add_argument("--resource-dir", default=os.path.join(LLVM, "clang-res"))
    ap.add_argument("--generated", default=os.path.join(ROOT, "generated"))
    ap.add_argument("--out", default=os.path.join(ROOT, "out", "clang-game"))
    ap.add_argument("--print-digest", action="store_true", help="print the inputs' digest (CMake checks it)")
    ap.add_argument("--check-stamp", metavar="DIR", help="exit 1 unless DIR was built in --mode from these inputs")
    a = ap.parse_args()
    gen = os.path.abspath(a.generated)
    if a.print_digest:
        print(inputs_digest(gen))
        return
    if a.check_stamp:
        sys.exit(check_stamp(a.check_stamp, gen, a))
    inc = [gen, os.path.join(ROOT, r"external\PS2Recomp\ps2xRuntime\include")]
    if not os.path.isdir(os.path.join(a.resource_dir, "include")):
        sys.exit("no clang resource headers in " + a.resource_dir)
    flags = compile_flags(a)
    os.makedirs(a.out, exist_ok=True)
    # One writer per output folder: BUILD.lock is locked while a build runs (the file itself stays).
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
    tools = toolchain_line(a)  # before compiling: the stamp certifies the tools the objects were made with
    regs = (sha256(os.path.join(gen, "register_functions.cpp")), sha256(os.path.join(gen, "ovl", "overlay_registry.cpp")))
    if inputs_digest(gen) != before:  # the registrar hashes must belong to the digested tree
        sys.exit("generated sources are changing: run it again when the regeneration is done")
    allsets = sets(gen, a.mode)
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
        p = subprocess.run(cmd, capture_output=True, text=True, env=CLANG_ENV,
                           creationflags=0x00004000)  # BELOW_NORMAL priority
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
    support = None
    if a.mode == "dll":
        # memcpy, memset, memmove and _fltused for every game DLL (no C runtime is linked).
        support = os.path.join(objroot, "ps2_guest_dll_support.obj")
        # Unwind records for its frames too (memcpy & co. save RDI/RSI): a stack walk may pass through them.
        p = subprocess.run([a.clang] + flags + ["-funwind-tables", "-fasynchronous-unwind-tables", "-c",
                                                 os.path.join(GUEST, "ps2_guest_dll_support.cpp"), "-o", support],
                           capture_output=True, text=True, env=CLANG_ENV)
        if p.returncode:
            sys.exit("support object failed: " + p.stderr[:2000])
    t1 = time.time()
    outputs = []
    if a.mode == "dll":
        # One link per DLL, objects in set order (the player-side build links them in the same order: byte-equal DLLs).
        groups = {}
        for s, (lib, objs) in libs.items():
            g = groups.setdefault(dll_of(s), ([], {}))
            g[0].extend(objs)
            g[1].update(dll_exports(s))
        links = [(name, objs, exports) for name, (objs, exports) in groups.items()]
    else:
        links = [(lib, objs, None) for s, (lib, objs) in libs.items()]
    for name, objs, exports in links:
        if a.mode == "dll":
            out = os.path.join(a.out, name + ".dll")
            # Git Bash would turn /flags into paths: lld-link takes -flags too. -noentry: no DllMain, no CRT start-up.
            # -Brepro: a content hash instead of the link time, so the same objects give the same bytes. Linked under
            # its final name in the object folder (the export directory records the file name), then moved.
            linked = os.path.join(objroot, name + ".dll")
            cmd = [a.lld] + DLL_LINK_FLAGS + ["-out:" + linked, "-implib:" + os.path.join(objroot, name + ".lib"), support]
        else:
            lib = name
            out = os.path.join(a.out, lib + ".lib")
            cmd = [a.lld, "/lib", "/out:" + out + TMP]
        with tempfile.NamedTemporaryFile("w", encoding="utf-8", suffix=".rsp", delete=False, dir=a.out) as rsp:
            rsp.write("\n".join('"%s"' % o for o in objs))
        try:
            p = subprocess.run(cmd + ["@" + rsp.name], capture_output=True, text=True, env=CLANG_ENV)
        finally:
            os.remove(rsp.name)
        if p.returncode:
            sys.exit("%s %s failed: %s" % (a.mode, name, (p.stdout + p.stderr)[:4000]))
        if a.mode == "dll":
            # The linker merges .CRT$XC* into .rdata, so look in the objects: with no CRT start-up, a static
            # initialiser in a game DLL would silently never run.
            for o in objs:
                with open(o, "rb") as f:
                    if b".CRT$XC" in f.read():
                        sys.exit("%s has a static initialiser (.CRT$XC*): the game DLLs have no CRT start-up" % o)
            problem = check_dll(linked, exports)
            if problem:
                sys.exit("%s: %s" % (os.path.basename(out), problem))
            os.replace(linked, out + TMP)
        os.replace(out + TMP, out)
        outputs.append(os.path.basename(out))
    # Anything else in this folder (the other mode's outputs, a set that no longer exists) is stale: remove it.
    for old in glob.glob(os.path.join(glob.escape(a.out), "*.lib")) + glob.glob(os.path.join(glob.escape(a.out), "*.dll")):
        if os.path.basename(old) not in outputs:
            os.remove(old)
    link_seconds = time.time() - t1
    if inputs_digest(gen) != before:
        sys.exit("generated sources changed during the build: run it again")
    if toolchain_line(a) != tools:
        sys.exit("clang, lld-link or the resource headers changed during the build: run it again")
    with open(stamp + ".tmp", "w", encoding="utf-8") as f:
        f.write("mode=%s\ngenerated=%s\ninputs=%s\nregister_functions=%s\noverlay_registry=%s\nflags=%s\nclang=%s\n"
                "jobs=%d\nseconds=%.0f\nlink_seconds=%.0f\n" % (
                    a.mode, gen.replace("\\", "/"), before, regs[0], regs[1], " ".join(flags), a.clang, a.jobs,
                    time.time() - t0, link_seconds))
        f.write("".join("output=%s\n" % o for o in outputs))
        # What the stamp certifies, so a replaced DLL or library fails --check-stamp.
        f.write("".join("output_sha256=%s %s\n" % (o, sha256(os.path.join(a.out, o))) for o in outputs))
        f.write(tools + chr(10))
    os.replace(stamp + ".tmp", stamp)
    print("[clang-game] done in %.0f s (link %.0f s), %d %s" % (time.time() - t0, link_seconds, len(links),
                                                               "DLLs" if a.mode == "dll" else "libs"))


DLL_LINK_FLAGS = ["-dll", "-noentry", "-nodefaultlib", "-machine:x64", "-Brepro"]


def check_dll(path, exports):
    """A game DLL must import nothing, run nothing at load (no entry point, no TLS) and export exactly the given names
    ({name: is code}): code exports must point at executable bytes, data exports must not (and none may be a
    forwarder). Returns None when it does, else what is wrong."""
    import struct
    with open(path, "rb") as f:
        d = f.read()
    try:
        pe = struct.unpack_from("<I", d, 0x3C)[0]
        if d[:2] != b"MZ" or d[pe:pe + 4] != b"PE\0\0":
            return "not a PE file"
        machine, nsec = struct.unpack_from("<HH", d, pe + 4)
        optsize = struct.unpack_from("<H", d, pe + 20)[0]
        opt = pe + 24
        if machine != 0x8664 or struct.unpack_from("<H", d, opt)[0] != 0x20B:
            return "not x64 PE32+"
        entry = struct.unpack_from("<I", d, opt + 16)[0]
        ndirs = min(struct.unpack_from("<I", d, opt + 108)[0], 16)
        dirs = [struct.unpack_from("<II", d, opt + 112 + 8 * i) for i in range(ndirs)] + [(0, 0)] * (16 - ndirs)
        secs = []
        for i in range(nsec):
            o = opt + optsize + 40 * i
            name = d[o:o + 8].rstrip(b"\0").decode("latin-1")
            vsize, va, rawsize, rawptr = struct.unpack_from("<IIII", d, o + 8)
            chars = struct.unpack_from("<I", d, o + 36)[0]
            secs.append((name, va, vsize, rawsize, rawptr, chars))
    except struct.error:
        return "truncated PE headers"

    def section(rva):
        for s in secs:
            if s[1] <= rva < s[1] + max(s[2], s[3]):
                return s
        return None

    def off(rva, size=1):
        """File offset of rva..rva+size, which must lie in one section's file-backed bytes."""
        s = section(rva)
        if s is None or rva + size > s[1] + min(s[2], s[3]) or s[4] + (rva - s[1]) + size > len(d):
            raise ValueError("rva 0x%x outside file-backed section bytes" % rva)
        return s[4] + rva - s[1]

    if entry:
        return "has an entry point (DllMain)"
    for idx, what in ((1, "imports"), (13, "delay imports"), (9, "TLS (callbacks run at load)"), (12, "an import table")):
        if dirs[idx][0] or dirs[idx][1]:
            return "has " + what
    exp_rva, exp_size = dirs[0]
    if not exp_rva or not exp_size:
        return "exports nothing"
    if not dirs[3][0] or not dirs[3][1]:
        return "has no exception directory (.pdata): host exceptions could not unwind through it"
    try:
        e = off(exp_rva, 40)
        nfuncs, nnames, funcs_rva, names_rva, ords_rva = struct.unpack_from("<IIIII", d, e + 20)
        have = {}
        for i in range(nnames):
            n = off(struct.unpack_from("<I", d, off(names_rva + 4 * i, 4))[0])
            end = d.index(b"\0", n)
            ordinal = struct.unpack_from("<H", d, off(ords_rva + 2 * i, 2))[0]
            if ordinal >= nfuncs:
                return "export ordinal out of range"
            have[d[n:end].decode("latin-1")] = struct.unpack_from("<I", d, off(funcs_rva + 4 * ordinal, 4))[0]
    except (ValueError, struct.error) as ex:
        return "bad export directory (%s)" % ex
    if nfuncs != len(exports) or set(have) != set(exports):
        return "exports %s, expected exactly %s" % (sorted(have), sorted(exports))
    for x in exports:
        if x not in have:
            return "does not export " + x
        rva = have[x]
        if exp_rva <= rva < exp_rva + exp_size:
            return "%s is a forwarder" % x
        s = section(rva)
        try:
            off(rva)  # the target byte exists in the file
        except ValueError:
            return "%s points outside the file's section bytes" % x
        if bool(section(rva)[5] & 0x20000000) != exports[x]:  # IMAGE_SCN_MEM_EXECUTE
            return "%s does not point at %s" % (x, "code" if exports[x] else "data")
    return None


main()
