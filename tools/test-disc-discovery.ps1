# Regression test for the disc discovery (docs/issue1-plan.md, criteria A and B). Needs a built player exe, an
# unpacked release folder to borrow the DLLs from, and a US disc image; makes a scratch folder and never touches the
# game's own folders or settings. No game is started: --find-disc only finds the disc and exits.
#   powershell -File tools\test-disc-discovery.ps1 -Exe out\kessen2-player\Release\kessen2.exe `
#       -Base work\release-101\unpacked-1.0.1 -Iso "game\Kessen II (USA).iso" -Scratch work\issue1\t-new
param(
    [Parameter(Mandatory)] [string]$Exe,
    [Parameter(Mandatory)] [string]$Base,
    [Parameter(Mandatory)] [string]$Iso,
    [Parameter(Mandatory)] [string]$Scratch,
    [string]$OldExe = '',      # the 1.0.1 kessen2.exe: helper modes must answer exactly as it did
    [switch]$Gui               # also starts the launcher for a second (a window opens): checks the log of a console start
)
$ErrorActionPreference = 'Continue'
$Exe = (Resolve-Path $Exe).Path; $Base = (Resolve-Path $Base).Path; $Iso = (Resolve-Path $Iso).Path
if (-not (Test-Path $Scratch)) { New-Item -ItemType Directory $Scratch | Out-Null }
$Scratch = (Resolve-Path $Scratch).Path
$run = Join-Path $Scratch 'prog dir'                 # a space in the path on purpose
$other = Join-Path $Scratch 'elsewhere'
if (-not (Test-Path "$run\kessen2.exe")) {
    robocopy $Base $run /E /NFL /NDL /NJH /NJS /XF '*.iso' | Out-Null
}
Copy-Item $Exe "$run\kessen2.exe" -Force
New-Item -ItemType Directory -Force $other | Out-Null
$env:K2_NO_MESSAGE_BOX = '1'
$fail = 0

function Link-Iso($dest) {
    $d = Split-Path $dest
    New-Item -ItemType Directory -Force $d | Out-Null
    if (-not (Test-Path $dest)) { cmd /c mklink /H "`"$dest`"" "`"$Iso`"" | Out-Null }
}
function Reset-State {
    Remove-Item "$run\*.iso", "$run\game\*.iso", "$run\kessen2.ini" -Force -ErrorAction SilentlyContinue
    Remove-Item "$run\logs" -Recurse -Force -ErrorAction SilentlyContinue
    Get-ChildItem $other -Force | Remove-Item -Recurse -Force -ErrorAction Stop   # a dirty scratch must fail the run, not pass it
    Remove-Item Env:K2_TEST_PICK -ErrorAction SilentlyContinue
}
function Run-Find([string]$cwd, [string[]]$more = @()) {
    Push-Location $cwd
    $o = & "$run\kessen2.exe" --find-disc --no-launcher @more 2>&1 | ForEach-Object { "$_" } | Out-String
    $rc = $LASTEXITCODE
    Pop-Location
    [pscustomobject]@{ Rc = $rc; Out = $o }
}
function Check([string]$name, $cond, $detail) {
    if ($cond) { "PASS  $name" } else { "FAIL  $name  -- $detail"; $script:fail++ }
}

$cwds = @($run, 'C:\Windows', $env:TEMP)

# 1. ISO beside the exe, three working directories (the reporter's case)
Reset-State; Link-Iso "$run\Kessen II (USA).iso"
foreach ($c in $cwds) { $r = Run-Find $c; Check "beside exe, cwd=$c" ($r.Rc -eq 0 -and $r.Out -match 'beside the program') $r.Out }
# 2. ISO in game\
Reset-State; Link-Iso "$run\game\Kessen II (USA).iso"
foreach ($c in $cwds) { $r = Run-Find $c; Check "game folder, cwd=$c" ($r.Rc -eq 0 -and $r.Out -match 'game folder') $r.Out }
# 3. Renamed ISO, spaces and a non-ASCII letter in the name
Reset-State; Link-Iso "$run\Kessen II kopie (é).iso"
$r = Run-Find 'C:\Windows'; Check 'renamed iso with space and non-ASCII' ($r.Rc -eq 0 -and $r.Out -match 'disc ') $r.Out
# 4. A file called .iso that is not a disc: ignored, nothing valid -> exit 2, no crash
Reset-State; [IO.File]::WriteAllBytes("$run\fake.iso", (New-Object byte[] 65536))
$r = Run-Find $run; Check 'invalid .iso only: exit 2' ($r.Rc -eq 2 -and $r.Out -match 'rejected') $r.Out
# 5. Explicit --iso: used as is, never searched around
Reset-State; Link-Iso "$run\Kessen II (USA).iso"
$r = Run-Find 'C:\Windows' @('--iso', "$other\nothere.iso"); Check 'explicit missing --iso: exit 2, no search' ($r.Rc -eq 2 -and $r.Out -notmatch 'beside the program') $r.Out
Link-Iso "$other\disc x.iso"
$r = Run-Find 'C:\Windows' @('--iso', "$other\disc x.iso"); Check 'explicit valid --iso with space' ($r.Rc -eq 0) $r.Out
# 6. Remembered path: used; moved -> ignored and the search goes on
Reset-State; Link-Iso "$other\remembered.iso"
Set-Content "$run\kessen2.ini" "iso = $other\remembered.iso   # test" -Encoding utf8
$r = Run-Find 'C:\Windows'; Check 'remembered path used' ($r.Rc -eq 0 -and $r.Out -match 'remembered') $r.Out
Remove-Item "$other\remembered.iso"; Link-Iso "$run\Kessen II (USA).iso"
$r = Run-Find 'C:\Windows'; Check 'moved remembered path ignored, search continues' ($r.Rc -eq 0 -and $r.Out -match 'has moved' -and $r.Out -match 'beside the program') $r.Out
# 7. Picker (test hook): a valid pick is validated, used and remembered; the next start finds it without the hook
Reset-State; Link-Iso "$other\picked.iso"
$env:K2_TEST_PICK = "$other\picked.iso"
$r = Run-Find 'C:\Windows'; Check 'valid pick accepted' ($r.Rc -eq 0 -and $r.Out -match 'chosen') $r.Out
Remove-Item Env:K2_TEST_PICK
Check 'valid pick remembered in kessen2.ini' ((Test-Path "$run\kessen2.ini") -and ((Get-Content "$run\kessen2.ini" -Raw) -match 'iso = .*picked\.iso')) 'ini missing the iso line'
$r = Run-Find 'C:\Windows'; Check 'remembered pick found on the next start' ($r.Rc -eq 0 -and $r.Out -match 'remembered') $r.Out
# 8. Invalid pick and cancel: exit 2, nothing remembered
Reset-State; [IO.File]::WriteAllBytes("$other\bad.iso", (New-Object byte[] 65536))
$env:K2_TEST_PICK = "$other\bad.iso"
$r = Run-Find 'C:\Windows'; Check 'invalid pick refused (exit 2)' ($r.Rc -eq 2 -and $r.Out -match 'not usable') $r.Out
Check 'invalid pick not remembered' (-not ((Test-Path "$run\kessen2.ini") -and ((Get-Content "$run\kessen2.ini" -Raw) -match 'iso = \S'))) 'remembered a bad disc'
$env:K2_TEST_PICK = 'cancel'
$r = Run-Find 'C:\Windows'; Check 'cancel: exit 2' ($r.Rc -eq 2 -and $r.Out -match 'cancelled') $r.Out
Check 'cancel not remembered' (-not ((Test-Path "$run\kessen2.ini") -and ((Get-Content "$run\kessen2.ini" -Raw) -match 'iso = \S'))) 'remembered after cancel'
# 9. No disc anywhere, no hook, unattended: exit 2 with the reason
Reset-State
$r = Run-Find 'C:\Windows'; Check 'no disc, unattended: exit 2 with reason' ($r.Rc -eq 2 -and $r.Out -match 'unattended') $r.Out
# 10. An explicit --iso that is not the US disc is refused (it used to be accepted for any file)
Reset-State; [IO.File]::WriteAllBytes("$other\notadisc.iso", (New-Object byte[] 65536))
$r = Run-Find 'C:\Windows' @('--iso', "$other\notadisc.iso"); Check 'explicit invalid --iso refused' ($r.Rc -eq 2 -and $r.Out -match 'cannot be used') $r.Out
# 10b. A copy cut short just after the boot program is refused (Codex round 4: it used to pass)
Reset-State
$fs = [IO.File]::OpenRead($Iso); $buf = New-Object byte[] (70MB); [void]$fs.Read($buf, 0, $buf.Length); $fs.Close()
[IO.File]::WriteAllBytes("$other\truncated.iso", $buf)
$r = Run-Find 'C:\Windows' @('--iso', "$other\truncated.iso"); Check 'truncated disc image refused' ($r.Rc -eq 2 -and $r.Out -match 'incomplete') $r.Out
Remove-Item "$other\truncated.iso"
# 11. Search order: the usual name in either place beats a renamed copy beside the exe
Reset-State; Link-Iso "$run\Aaa renamed.iso"; Link-Iso "$run\game\Kessen II (USA).iso"
$r = Run-Find 'C:\Windows'; Check 'canonical name in game\ before a renamed copy beside the exe' ($r.Rc -eq 0 -and $r.Out -match 'game folder') $r.Out
# 12. A relative remembered path is relative to the program folder, not the working folder
Reset-State; Link-Iso "$run\rel\d.iso"
Set-Content "$run\kessen2.ini" "iso = rel\d.iso" -Encoding ascii
$r = Run-Find 'C:\Windows'; Check 'relative remembered path resolved against the program folder' ($r.Rc -eq 0 -and $r.Out -match 'remembered') $r.Out
Remove-Item "$run\rel" -Recurse -Force
# 13. A '#' in the path survives remembering (the picker's choice is written, then read back on the next start)
Reset-State; Link-Iso "$other\Games#1\disc.iso"
$env:K2_TEST_PICK = "$other\Games#1\disc.iso"
$r = Run-Find 'C:\Windows'; Check 'pick with # accepted' ($r.Rc -eq 0 -and $r.Out -match 'chosen') $r.Out
Remove-Item Env:K2_TEST_PICK
$r = Run-Find 'C:\Windows'; Check '# in a remembered path round-trips' ($r.Rc -eq 0 -and $r.Out -match 'remembered' -and $r.Out -match 'Games#1') $r.Out
# 13b. ... and a " #" (space before the hash) in the path, which an unquoted ini line would cut at the comment
Reset-State; Link-Iso "$other\Games #2\disc.iso"
$env:K2_TEST_PICK = "$other\Games #2\disc.iso"
$r = Run-Find 'C:\Windows'; Check 'pick with " #" accepted' ($r.Rc -eq 0 -and $r.Out -match 'chosen, remembered') $r.Out
Remove-Item Env:K2_TEST_PICK
$r = Run-Find 'C:\Windows'; Check '" #" in a remembered path round-trips (quoted in the ini)' ($r.Rc -eq 0 -and $r.Out -match 'remembered' -and $r.Out -match 'Games #2') $r.Out
# 14. Names outside the ANSI code page (CJK folder and file) all the way through discovery
Reset-State; $cjk = -join [char[]](0x6C7A, 0x6226, 0x20, 0x2160)   # a folder with CJK letters and a Roman numeral
Link-Iso "$run\game\$cjk\$(-join [char[]](0x5149, 0x6804)).iso"
Move-Item "$run\game\$cjk\$(-join [char[]](0x5149, 0x6804)).iso" "$run\game\$(-join [char[]](0x5149, 0x6804)).iso"
$r = Run-Find 'C:\Windows'; Check 'CJK file name found in game\' ($r.Rc -eq 0 -and $r.Out -match 'game folder') $r.Out
$r = Run-Find 'C:\Windows' @('--iso', "$run\game\$(-join [char[]](0x5149, 0x6804)).iso"); Check 'CJK explicit --iso' ($r.Rc -eq 0) $r.Out
Remove-Item "$run\game\$cjk" -Recurse -Force -ErrorAction SilentlyContinue

# 15. Plain starts with a console of their own (no redirected stdout), as a double-click or Steam shortcut would be:
#     the reason is in logs\start-error.txt, the play logs are not rotated by a failed start, a start that gets past the disc
#     writes logs\kessen2.log.
function Run-Plain([string]$cwd, [string]$arguments) {
    $sp = @{ FilePath = "$run\kessen2.exe"; WorkingDirectory = $cwd; Wait = $true; PassThru = $true; WindowStyle = 'Hidden' }
    if ($arguments) { $sp.ArgumentList = $arguments }
    $p = Start-Process @sp
    $p.ExitCode
}
function Err-Text { if (Test-Path "$run\logs\start-error.txt") { Get-Content "$run\logs\start-error.txt" -Raw } else { '' } }
Reset-State; New-Item -ItemType Directory -Force "$run\logs" | Out-Null; Set-Content "$run\logs\kessen2.log" 'sentinel: the last real session' -Encoding ascii
Check 'the sentinel log exists before the failed starts' ((Test-Path "$run\logs\kessen2.log") -and ((Get-Content "$run\logs\kessen2.log" -Raw) -match 'sentinel')) 'sentinel not created'
$rc = Run-Plain 'C:\Windows' ''
Check 'plain start, no disc: exit 2' ($rc -eq 2) "rc=$rc"
Check 'plain start, no disc: reason in logs\start-error.txt' ((Err-Text) -match 'no disc image found') (Err-Text)
Check 'a failed start did not rotate the play log' ((Get-Content "$run\logs\kessen2.log" -Raw) -match 'sentinel' -and -not (Test-Path "$run\logs\kessen2.log.1")) 'log rotated'
$rc = Run-Plain 'C:\Windows' '--no-such-option'
Check 'plain start, bad argument: exit 2, reason in start-error.txt' ($rc -eq 2 -and (Err-Text) -match 'no-such-option') "rc=$rc $(Err-Text)"
[IO.File]::WriteAllBytes("$other\notadisc.iso", (New-Object byte[] 65536))   # exists, but is not the disc
$rc = Run-Plain 'C:\Windows' "--iso `"$other\notadisc.iso`""
Check 'plain start, explicit invalid disc: exit 2, reason in start-error.txt' ($rc -eq 2 -and (Err-Text) -match 'cannot be used') "rc=$rc $(Err-Text)"
if ($Gui) {
    Reset-State; Link-Iso "$run\Kessen II (USA).iso"; New-Item -ItemType Directory -Force "$run\logs" | Out-Null
    Set-Content "$run\logs\start-error.txt" 'stale' -Encoding ascii
    Check 'the stale start-error.txt exists before the start' (Test-Path "$run\logs\start-error.txt") 'could not create it'
    $env:K2_LAUNCHER_SHOT = "$Scratch\gui-shot.png"; Remove-Item $env:K2_LAUNCHER_SHOT -ErrorAction SilentlyContinue
    $rc = Run-Plain $Scratch '--launcher --no-update-check'
    Remove-Item Env:K2_LAUNCHER_SHOT
    $log = if (Test-Path "$run\logs\kessen2.log") { Get-Content "$run\logs\kessen2.log" -Raw } else { '' }
    Check 'plain start past the disc: exit 0 and the launcher drew' ($rc -eq 0 -and (Test-Path "$Scratch\gui-shot.png")) "rc=$rc"
    Check 'plain start past the disc: logs\kessen2.log holds the disc line' ($log -match 'disc image \(beside the program\)') $log
    Check 'a stale start-error.txt is removed once the start gets past the disc' (-not (Test-Path "$run\logs\start-error.txt")) 'still there'
}

# 16. Helper modes answer exactly as 1.0.1 did (exit code and output), with and without a disc beside the exe
if ($OldExe) {
    $OldExe = (Resolve-Path $OldExe).Path
    Copy-Item $OldExe "$run\kessen2-old.exe" -Force
    Reset-State; Link-Iso "$run\Kessen II (USA).iso"
    $cases = @(@('--build-game-code'), @('--prepare'), @('--make-hd-textures'), @('--make-ai-movies'), @('--check-japanese-voice'),
               @('--build-game-code', '--iso', "$other\missing.iso"), @('--prepare', '--iso', "$other\missing.iso"),
               @('--check-japanese-voice', '--iso', "$other\missing.iso"), @('--make-hd-textures', '--iso', "$other\missing.iso"))
    foreach ($c in $cases) {
        foreach ($cwd in @($run, 'C:\Windows')) {
            Push-Location $cwd
            $new = & "$run\kessen2.exe" @c 2>&1 | ForEach-Object { "$_" } | Out-String; $nrc = $LASTEXITCODE
            $old = & "$run\kessen2-old.exe" @c 2>&1 | ForEach-Object { "$_" } | Out-String; $orc = $LASTEXITCODE
            Pop-Location
            Check "helper mode same as 1.0.1: $($c -join ' ') (cwd $(Split-Path $cwd -Leaf))" ($nrc -eq $orc -and $new -eq $old) "rc new=$nrc old=$orc`nnew: $new`nold: $old"
        }
    }
    Check 'helper modes did not touch the play log' (-not (Test-Path "$run\logs\kessen2.log")) 'a log was written'
    Remove-Item "$run\kessen2-old.exe" -Force
}

Reset-State
if ($fail) { "`n$fail check(s) FAILED"; exit 1 } else { "`nall checks passed"; exit 0 }
