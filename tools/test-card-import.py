"""Cross-checks app/card_import.cpp against cards made by an independent tool (mymcplus, as in
tools/make-pcsx2-card.sh): the importer must give back the files byte for byte, from a raw card and from a PSU export.
Needs the test driver (work/cardtest/test-card-import.exe, built from tools/test-card-import.cpp), mymcplus in
D:/Tools/mymcplus and a save folder to put on the card (local game data, never committed): argv[1], default
work/saves/after-tutorial-20261128/BASLUS-20275DATA. It imports mymcplus through PYTHONPATH."""
import hashlib, os, shutil, subprocess, sys

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
exe = os.path.join(root, "work", "cardtest", "test-card-import.exe")
save = sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, "work", "saves", "after-tutorial-20261128", "BASLUS-20275DATA")
mymc = r"D:/Tools/mymcplus"
scratch = os.path.join(root, "work", "cardtest", "py")
shutil.rmtree(scratch, ignore_errors=True)
os.makedirs(scratch)
fails = 0

def check(cond, what):
    global fails
    print(("ok   " if cond else "FAIL ") + what)
    fails += 0 if cond else 1

def sha(p):
    return hashlib.sha256(open(p, "rb").read()).hexdigest()

def mc(card, *a):
    env = dict(os.environ, PYTHONPATH=mymc)
    subprocess.run([sys.executable, "-m", "mymcplus", card, *a], check=True, env=env, capture_output=True)

def run(*a):
    p = subprocess.run([exe, "import", *a], capture_output=True, text=True)
    return p.returncode, p.stdout

if not os.path.isdir(save) or not os.path.isdir(mymc):
    print("skipped: needs the save folder and mymcplus")
    sys.exit(0)
files = sorted(os.listdir(save))
card = os.path.join(scratch, "k.ps2")
mc(card, "format")
mc(card, "mkdir", "BASLUS-20275DATA")
mc(card, "add", "-d", "BASLUS-20275DATA", *[os.path.join(save, f) for f in files])
mc(card, "mkdir", "BESLES-00000")                       # another game's directory beside it
for kind, src in (("card", card),):
    mcroot = os.path.join(scratch, "mc-" + kind)
    rc, out = run(src, mcroot)
    check(rc == 0, kind + " import exits 0: " + out.strip())
    for f in files:
        check(os.path.isfile(os.path.join(mcroot, "BASLUS-20275DATA", f)) and
              sha(os.path.join(mcroot, "BASLUS-20275DATA", f)) == sha(os.path.join(save, f)), kind + " file identical: " + f)
    check(sorted(os.listdir(os.path.join(mcroot, "BASLUS-20275DATA"))) == files, kind + " no extra or missing files")
# the PSU export of the same save (mymcplus writes <dir>.psu into the folder given by -d)
exp = subprocess.run([sys.executable, "-m", "mymcplus", card, "export", "-d", scratch, "BASLUS-20275DATA"],
                     env=dict(os.environ, PYTHONPATH=mymc), capture_output=True, text=True)
psu = os.path.join(scratch, "BASLUS-20275DATA.psu")
check(exp.returncode == 0 and os.path.isfile(psu), "mymcplus exported a PSU: " + (exp.stderr or exp.stdout).strip()[:200])
if os.path.isfile(psu):
    mcroot = os.path.join(scratch, "mc-psu")
    rc, out = run(psu, mcroot)
    check(rc == 0, "psu import exits 0: " + out.strip())
    for f in files:
        check(sha(os.path.join(mcroot, "BASLUS-20275DATA", f)) == sha(os.path.join(save, f)), "psu file identical: " + f)
sys.exit(1 if fails else 0)
