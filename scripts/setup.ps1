# Windows twin of scripts/setup.sh: the toolkit submodule and its Python venv,
# no WSL needed.
#
#   ssx3-recomp\third_party\xboxrecomp   DouglasHalse/xboxrecomp, branch android-port-018
#   ssx3-recomp\                          this repo
#   ssx3-recomp\game\                     your own rip: default.xbe + data\ (not in git)
#
# Needs git and Python 3.9+ on PATH. Creates third_party\xboxrecomp\.venv with
# capstone. Safe to re-run.
#   powershell -ExecutionPolicy Bypass -File scripts\setup.ps1
# Native tools write progress to stderr, which "Stop" would turn into a
# fatal error under Windows PowerShell 5.1: exit codes are checked instead.
$ErrorActionPreference = "Continue"

$here = Split-Path -Parent $PSScriptRoot
$tk = Join-Path $here "third_party\xboxrecomp"

function RunGit { & git @args; if ($LASTEXITCODE) { throw "git $args failed" } }

# The toolkit is a submodule: the commit this repo records is the commit the
# build uses, so there is no tag and no patch to keep in step.
if (-not (Test-Path (Join-Path $tk "CMakeLists.txt"))) {
    RunGit -C $here submodule update --init --recursive
}
$dirty = & git -C $tk status --porcelain --untracked-files=no
if ($dirty) { Write-Warning "toolkit has local changes: this build is not the pinned commit" }
"toolkit: " + (& git -C $tk rev-parse --short HEAD) + " " + (& git -C $tk rev-parse --abbrev-ref HEAD)

$py = Join-Path $tk ".venv\Scripts\python.exe"
if (-not (Test-Path $py)) {
    & python -m venv (Join-Path $tk ".venv")
    if ($LASTEXITCODE) { throw "python -m venv failed (is Python 3.9+ on PATH?)" }
}
& $py -c "import capstone" 2>$null
if ($LASTEXITCODE) {
    & $py -m pip install -q capstone==5.0.9
    if ($LASTEXITCODE) { throw "pip install capstone failed" }
}
& $py -c "import capstone; print('capstone ok')"
