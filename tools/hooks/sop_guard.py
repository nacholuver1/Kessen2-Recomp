"""PreToolUse guard for Claude Code in this project (2026-11-29).

Reads the hook payload (JSON on stdin) and enforces the few SOP rules that a tool call can show:
- blocks edits to the runtime headers compiled into all generated code (ABI rule, CLAUDE.md);
- blocks hand edits of generated code (`generated/`), and `git commit --no-verify`;
- adds the launch rules to any command that starts the game or PCSX2;
- warns when a build is not started at low priority.
Silent (exit 0, no output) for everything else. Run with: python -I tools/hooks/sop_guard.py
"""
import json
import re
import sys


def out(decision=None, reason=None, context=None):
    hso = {"hookEventName": "PreToolUse"}
    if decision:
        hso["permissionDecision"] = decision
        hso["permissionDecisionReason"] = reason
    if context:
        hso["additionalContext"] = context
    print(json.dumps({"hookSpecificOutput": hso}))
    sys.exit(0)


def norm(path):
    return path.replace("\\", "/").lower()


ABI_HEADERS = re.compile(r"external/ps2recomp/ps2xruntime/include/")
GENERATED = re.compile(r"(^|/)kessen ii/generated/|^generated/")

# Only at a command position (start, after ; & | ( or a leading `sh`/`&`/Start-Process), so notes and
# heredocs that merely mention a script do not trigger the reminder.
LAUNCH = re.compile(r"(^|[;&|(]\s*)(\S*=\S*\s+)*((sh|bash|&|Start-Process(\s+-FilePath)?)\s+)?[\"']?[^\s\"']*"
                    r"(kessen2\.exe|pcsx2-qt(\.exe)?|replay-save\.sh|hang-diag\.sh|switch-test\.sh|hang-catch\.sh"
                    r"|iop-test\.sh|check-replay-guard\.sh)",
                    re.IGNORECASE | re.MULTILINE)
LAUNCH_RULES = (
    "SOP launch check (tools/hooks/sop_guard.py): this command starts the game or the emulator. "
    "(1) If the user is present, they approved this kind of run and this many runs; otherwise ask first. "
    "(2) Tell the user whether to keep hands off the controller/keyboard and when they are free again. "
    "(3) Unattended windows go to the upper right (work/place-window.ps1). "
    "(4) Replays protect the memory card (work/replay-save.sh) and must be shown to have stayed on "
    "course before any diagnostic from them is trusted."
)
BUILD = re.compile(r"cmake\s+--build|msbuild", re.IGNORECASE)
LOW_PRIORITY = re.compile(r"start\s+/low|run-pipeline\.sh|K2_LOW_PRIORITY", re.IGNORECASE)


def main():
    try:
        payload = json.load(sys.stdin)
    except Exception:
        return  # never break a tool call on a malformed payload
    tool = payload.get("tool_name", "")
    tin = payload.get("tool_input", {}) or {}

    if tool in ("Edit", "Write", "MultiEdit", "NotebookEdit"):
        path = norm(tin.get("file_path", "") or tin.get("notebook_path", ""))
        if ABI_HEADERS.search(path):
            out("deny", "SOP/CLAUDE.md: ps2xRuntime/include headers are compiled into all generated code (an "
                        "ABI). Put diagnostics in a .cpp and declare the accessor where it is used. A real header "
                        "change needs the user's OK and a clean full rebuild (never stop it halfway or reset "
                        "timestamps).")
        if GENERATED.search(path):
            out("deny", "CLAUDE.md hard rule: never hand-edit generated code. Fix the TOML config, the runtime or "
                        "override layer, or the PS2Recomp fork instead.")
        return

    if tool in ("Bash", "PowerShell"):
        cmd = tin.get("command", "") or ""
        # A real git command (start of a command), not the words inside a heredoc or a message.
        if re.search(r"(^|[;&|(]\s*)git(\s+-c\s+\S+)*\s+commit\b[^\n`'\"]*--no-verify", cmd, re.MULTILINE):
            out("deny", "CLAUDE.md hard rule: never bypass the content-check hook with --no-verify.")
        notes = []
        if LAUNCH.search(cmd):
            notes.append(LAUNCH_RULES)
        if BUILD.search(cmd) and not LOW_PRIORITY.search(cmd):
            notes.append("SOP build check: while the user is at the PC, build at low priority on half the cores "
                         "(cmd //c \"start /low /affinity FF00 /b /wait cmake --build ...\"). After the build, check "
                         "the exe's time stamp.")
        if notes:
            out(context=" ".join(notes))


if __name__ == "__main__":
    main()
