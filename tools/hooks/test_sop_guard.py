# Cases for tools/hooks/sop_guard.py (run from the project root: python -I tools/hooks/test_sop_guard.py). Expected: block / note / quiet.
import json
import subprocess
import sys

CASES = [
    ("Bash", "git commit --no-verify -m x", "block"),
    ("Bash", "cd x && git -c user.name=a commit -q --no-verify -m y", "block"),
    ("Bash", "cat >> f <<EOF\nDone: blocks `git commit --no-verify`; adds\nEOF", "quiet"),
    ("Bash", 'git commit -m "mention --no-verify in text"', "quiet"),
    ("Bash", "git commit -q -m ok", "quiet"),
    ("Bash", "sh work/replay-save.sh t work/runan.rec", "note"),
    ("Bash", "cd \"/d/Kessen II\" && PS2X_WATCH=0x1 SECONDS_RUN=40 sh work/replay-save.sh t work/runan.rec", "note"),
    ("Bash", "./out/kessen2/Release/kessen2.exe --seconds 30", "note"),
    ("PowerShell", "Start-Process -FilePath \"D:\\Tools\\pcsx2-v2.8.2\\pcsx2-qt.exe\" -ArgumentList '-fastboot'", "note"),
    ("Bash", "cat >> notes.md <<'EOF'\n- Replays run through work/replay-save.sh and kessen2.exe\nEOF", "quiet"),
    ("Bash", "cmake --build out/kessen2 --config Release", "note"),
    ("Bash", 'cmd //c "start /low /affinity FF00 /b /wait cmake --build out/kessen2"', "quiet"),
    ("Edit", r"D:\Kessen II\external\PS2Recomp\ps2xRuntime\include\ps2_runtime.h", "block"),
    ("Edit", r"D:\Kessen II\generated\FUN_00114720_0x114720.cpp", "block"),
    ("Edit", r"D:\Kessen II\app\main.cpp", "quiet"),
]

fails = 0
for tool, arg, want in CASES:
    tin = {"command": arg} if tool in ("Bash", "PowerShell") else {"file_path": arg}
    r = subprocess.run([sys.executable, "-I", "tools/hooks/sop_guard.py"], input=json.dumps({"tool_name": tool, "tool_input": tin}),
                       capture_output=True, text=True)
    got = "quiet"
    if r.stdout.strip():
        h = json.loads(r.stdout)["hookSpecificOutput"]
        got = "block" if h.get("permissionDecision") == "deny" else "note"
    ok = got == want
    fails += not ok
    print(("ok  " if ok else "FAIL"), want, got, tool, arg.splitlines()[0][:60])
print("failures:", fails)
sys.exit(1 if fails else 0)
