#!/usr/bin/env bash
set -Eeuo pipefail
umask 022

mode="${1:-build}"
case "$mode" in build|test|check) ;; *) echo 'Use build, test or check' >&2; exit 2;; esac
if [[ "$(id -u)" == 0 ]]; then
    echo 'Builds and tests must run as a non-root user.' >&2
    exit 2
fi
mkdir -p "$XDG_RUNTIME_DIR" "$XDG_CACHE_HOME" "$XDG_CONFIG_HOME" "$XDG_DATA_HOME"
chmod 700 "$XDG_RUNTIME_DIR"

if [[ "$mode" == check ]]; then
    exec /usr/local/bin/check-toolchain.sh
fi

jobs="${PARALLELLAB_JOBS:-4}"
if [[ ! "$jobs" =~ ^[1-9][0-9]*$ ]] || (( jobs > 32 )); then
    echo 'PARALLELLAB_JOBS must be between 1 and 32.' >&2
    exit 2
fi

source_root=/opt/parallellab/source
fingerprint="$(cat /opt/parallellab/build-fingerprint)"
if [[ ! "$fingerprint" =~ ^[a-f0-9]{64}$ ]]; then
    echo 'Invalid build fingerprint.' >&2
    exit 2
fi
build_root="/work/$fingerprint"
mkdir -p "$build_root" /artifacts/app /artifacts/tests /artifacts/reports
# Общий том защищён от одновременного запуска builder и test.
exec 9>/work/build.lock
flock 9

if [[ "$mode" == test ]]; then
    rm -f -- /artifacts/reports/qt-test.txt /artifacts/reports/qt-test.xml \
        /artifacts/reports/build-tests.log /artifacts/reports/toolchain-runtime.txt
fi
cp /home/parallellab/toolchain.txt /opt/parallellab/packages.txt /artifacts/reports/
printf '%s\n' "$fingerprint" > /artifacts/reports/build-fingerprint.txt
echo "Build cache: $build_root"
echo "User: $(id -u):$(id -g); jobs: $jobs"

build_project() {
    local project="$1" directory="$2" log="$3"
    mkdir -p "$directory"
    (
        cd "$directory"
        qmake6 "$project" CONFIG+=release CONFIG-=debug
        make -j"$jobs"
    ) 2>&1 | tee "$log"
}

build_project "$source_root/ParallelLab.pro" "$build_root/app" /artifacts/reports/build-app.log
cp "$build_root/app/bin/ParallelLab" /artifacts/app/ParallelLab
ldd /artifacts/app/ParallelLab > /artifacts/reports/app-libraries.txt
sha256sum /artifacts/app/ParallelLab > /artifacts/reports/app-sha256.txt

if [[ "$mode" == build ]]; then
    echo 'Application exported to /artifacts/app/ParallelLab'
    exit 0
fi

/usr/local/bin/check-toolchain.sh | tee /artifacts/reports/toolchain-runtime.txt
build_project "$source_root/tests/tests.pro" "$build_root/tests" /artifacts/reports/build-tests.log
cp "$build_root/tests/bin/ParallelLabTests" /artifacts/tests/ParallelLabTests

# Отчёты пишутся напрямую на хост даже при провале тестов.
status=0
"$build_root/tests/bin/ParallelLabTests" \
    -o /artifacts/reports/qt-test.txt,txt \
    -o /artifacts/reports/qt-test.xml,junitxml || status=$?
cat /artifacts/reports/qt-test.txt
if (( status == 0 )) && grep -Eq '^SKIP[[:space:]]*:' /artifacts/reports/qt-test.txt; then
    echo 'Container toolchain must run all tests without skips.' >&2
    status=1
fi
exit "$status"
