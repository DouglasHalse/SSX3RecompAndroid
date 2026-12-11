#!/usr/bin/env bash
# One-time setup: the toolkit submodule and its Python venv.
#
#   ssx3-recomp/third_party/xboxrecomp   DouglasHalse/xboxrecomp, branch android-port-018
#   ssx3-recomp/                          this repo
#   <parent>/SSX3                         your own rip: default.xbe + data/ (not in git)
#
# Also creates third_party/xboxrecomp/.venv with capstone. Safe to re-run.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TK="$HERE/third_party/xboxrecomp"

# The toolkit is a submodule: the commit this repo records is the commit the
# build uses, so there is no tag and no patch to keep in step.
if [ ! -f "$TK/CMakeLists.txt" ]; then
    git -C "$HERE" submodule update --init --recursive
fi
if [ -n "$(git -C "$TK" status --porcelain --untracked-files=no)" ]; then
    echo "toolkit has local changes: this build is not the pinned commit" >&2
fi
echo "toolkit: $(git -C "$TK" rev-parse --short HEAD) $(git -C "$TK" rev-parse --abbrev-ref HEAD)"

# Python venv with capstone. This WSL box had no pip and no ensurepip, so the
# fallback makes a pip-less venv and unzips the official wheel into it after
# checking its hash.
if ! "$TK/.venv/bin/python" -c "import capstone" 2>/dev/null; then
    if python3 -m venv "$TK/.venv" 2>/dev/null && "$TK/.venv/bin/python" -m pip --version >/dev/null 2>&1; then
        "$TK/.venv/bin/python" -m pip install -q capstone==5.0.9
    else
        rm -rf "$TK/.venv"
        python3 -m venv --without-pip "$TK/.venv"
        WHL=capstone-5.0.9-py3-none-manylinux_2_17_x86_64.manylinux2014_x86_64.whl
        SHA=273fd8d747d2e35c88f91450be51a603ecfaafb00d96d9f315dcb8689c86193e
        TMP="$(mktemp -d)"
        curl -sSL -o "$TMP/$WHL" "https://files.pythonhosted.org/packages/d1/39/17747862222bb062e86b501f1f148d5ff589b77908b080d30f7f085cbfb7/$WHL"
        echo "$SHA  $TMP/$WHL" | sha256sum -c -
        SP="$("$TK/.venv/bin/python" -c "import sysconfig; print(sysconfig.get_paths()['purelib'])")"
        python3 -m zipfile -e "$TMP/$WHL" "$SP"
        rm -rf "$TMP"
    fi
fi
"$TK/.venv/bin/python" -c "import capstone; print('capstone ok')"
