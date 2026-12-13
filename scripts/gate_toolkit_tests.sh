#!/usr/bin/env bash
# Run the toolkit's C regression suite (third_party/xboxrecomp/tests/*).
#
#   scripts/gate_toolkit_tests.sh [name...]      # default: every test project
#
# Each test directory is its own CMake project that compiles the one source
# file it tests (the toolkit's README: "one CMake project each"), so the runner
# is a loop of configure -> build -> ctest. Writes a TSV and a summary under
# build/gate/toolkit/, and exits non-zero if any test fails to build or pass.
#
# Tests are skipped by exit code 77 by their own code when the platform lacks
# what they need (POSIX-only cases on Windows, say): SKIP is not a failure.
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
# cmake/ctest here are native Windows programs: MSYS /c/ paths do not exist to
# them, so hand them C:/ ones.
if command -v cygpath >/dev/null 2>&1; then ROOTN=$(cygpath -m "$ROOT"); else ROOTN=$ROOT; fi
TESTS=$ROOTN/third_party/xboxrecomp/tests
OUT=${OUT:-$ROOTN/build/gate/toolkit}
GEN=${GEN:-"Visual Studio 17 2022"}
CONFIG=${CONFIG:-Release}
TIMEOUT=${TIMEOUT:-120}
CMAKE=${CMAKE:-cmake}
CTEST=${CTEST:-ctest}

mkdir -p "$OUT"
TSV=$OUT/results.tsv
printf 'test\tresult\tseconds\n' > "$TSV"

list() {
    if [ $# -gt 0 ]; then
        printf '%s\n' "$@"
    else
        for d in "$TESTS"/*/; do
            [ -f "$d/CMakeLists.txt" ] && basename "$d"
        done
    fi
}

npass=0; nfail=0; nskip=0; nbuild=0
failures=()

for name in $(list "$@"); do
    src=$TESTS/$name
    bd=$OUT/$name
    if [ ! -f "$src/CMakeLists.txt" ]; then
        printf '%s\tno-cmake\t0\n' "$name" >> "$TSV"
        continue
    fi
    t0=$(date +%s)
    if ! "$CMAKE" -S "$src" -B "$bd" -G "$GEN" -A x64 > "$OUT/$name.configure.log" 2>&1; then
        printf '%s\tconfigure-fail\t0\n' "$name" >> "$TSV"
        printf 'configure-fail %s\n' "$name"
        nbuild=$((nbuild + 1)); failures+=("$name (configure)")
        continue
    fi
    if ! "$CMAKE" --build "$bd" --config "$CONFIG" --parallel 8 > "$OUT/$name.build.log" 2>&1; then
        printf '%s\tbuild-fail\t0\n' "$name" >> "$TSV"
        printf 'build-fail %s\n' "$name"
        nbuild=$((nbuild + 1)); failures+=("$name (build)")
        continue
    fi
    if "$CTEST" --test-dir "$bd" -C "$CONFIG" --timeout "$TIMEOUT" --output-on-failure \
            > "$OUT/$name.test.log" 2>&1; then
        printf '%s\tpass\t%d\n' "$name" "$(( $(date +%s) - t0 ))" >> "$TSV"
        npass=$((npass + 1))
    elif grep -q "No tests were found" "$OUT/$name.test.log" 2>/dev/null; then
        printf '%s\tno-tests\t0\n' "$name" >> "$TSV"
    else
        skipped=$(grep -c "Skipped" "$OUT/$name.test.log" 2>/dev/null)
        failed=$(grep -c "Failed" "$OUT/$name.test.log" 2>/dev/null)
        if [ "${failed:-0}" -eq 0 ] && [ "${skipped:-0}" -gt 0 ]; then
            printf '%s\tskip\t0\n' "$name" >> "$TSV"
            nskip=$((nskip + 1))
        else
            printf '%s\tfail\t0\n' "$name" >> "$TSV"
            printf 'FAIL %s\n' "$name"
            nfail=$((nfail + 1)); failures+=("$name")
        fi
    fi
done

printf 'suite: %d pass, %d skip, %d fail, %d build-fail, log %s\n' \
       "$npass" "$nskip" "$nfail" "$nbuild" "$TSV"
for f in "${failures[@]:-}"; do
    [ -n "$f" ] && printf '  %s\n' "$f"
done
[ $((nfail + nbuild)) -eq 0 ]
