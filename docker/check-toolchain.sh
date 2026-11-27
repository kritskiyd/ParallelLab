#!/usr/bin/env bash
set -Eeuo pipefail

if [[ "$(id -u)" == 0 ]]; then
    echo 'Toolchain checks must run as a non-root user.' >&2
    exit 2
fi
temporary="$(mktemp -d /tmp/parallellab-toolchain.XXXXXXXX)"
trap 'rm -rf -- "$temporary"' EXIT

echo "Architecture: $(uname -m)"
echo "User: $(id -u):$(id -g)"
qmake6 --version
qt_version="$(qmake6 -query QT_VERSION)"
if [[ "$(printf '%s\n' 6.8.0 "$qt_version" | sort -V | head -n 1)" != 6.8.0 ]]; then
    echo "Qt >= 6.8 is required; found $qt_version" >&2
    exit 1
fi
g++ --version
make --version
pkg-config --modversion Qt6Core Qt6Widgets Qt6Sql Qt6Test
test -f "$(qmake6 -query QT_INSTALL_PLUGINS)/sqldrivers/libqsqlite.so"
if command -v cmake >/dev/null; then
    echo 'CMake is not part of this qmake toolchain.' >&2
    exit 1
fi

g++ -std=c++20 -O2 -Wall -Wextra -fopenmp \
    /opt/parallellab/checks/openmp.cpp -o "$temporary/openmp"
OMP_NUM_THREADS=2 OMP_DYNAMIC=false "$temporary/openmp"

mpic++ --showme:version
ompi_info --version
mpic++ -std=c++20 -O2 -Wall -Wextra -DOMPI_SKIP_MPICXX=1 \
    /opt/parallellab/checks/mpi.cpp -o "$temporary/mpi"
mpirun --oversubscribe --bind-to none -n 2 "$temporary/mpi"
echo 'C++20, Qt, SQLite plugin, OpenMP and MPI checks passed.'
