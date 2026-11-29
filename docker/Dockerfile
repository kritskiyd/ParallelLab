# syntax=docker/dockerfile:1
FROM ubuntu:26.04@sha256:d66b366dac61b575bee2aef07e9c26e8070096fbe84a3d4d3eb0da069b5d76db

ARG BUILD_UID=10001
ARG BUILD_GID=10001

RUN apt-get update \
    && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        build-essential \
        g++ \
        make \
        qt6-base-dev \
        qt6-svg-dev \
        qmake6 \
        qt6-base-dev-tools \
        qt6-qpa-plugins \
        libqt6sql6-sqlite \
        fonts-dejavu-core \
        openmpi-bin \
        libopenmpi-dev \
        pkg-config \
        git \
        ca-certificates \
        util-linux \
    && rm -rf /var/lib/apt/lists/* \
    && ! command -v cmake

RUN case "$BUILD_UID:$BUILD_GID" in *[!0-9:]*|:*|*:) exit 2;; esac \
    && test "$BUILD_UID" -gt 0 && test "$BUILD_GID" -gt 0 \
    && (getent group "$BUILD_GID" >/dev/null || groupadd --gid "$BUILD_GID" parallellab) \
    && (getent passwd "$BUILD_UID" >/dev/null || useradd --uid "$BUILD_UID" --gid "$BUILD_GID" --no-create-home --shell /bin/bash parallellab) \
    && install -d -o "$BUILD_UID" -g "$BUILD_GID" /work /artifacts /home/parallellab

WORKDIR /opt/parallellab/source
COPY ParallelLab.pro ./
COPY src/ ./src/
COPY resources/ ./resources/
COPY config/ ./config/
COPY tests/ ./tests/
COPY docker/checks/ /opt/parallellab/checks/
COPY --chmod=755 docker/container-entrypoint.sh docker/check-toolchain.sh /usr/local/bin/

RUN { \
        uname -m; \
        qmake6 -query QT_VERSION; \
        g++ -dumpfullversion; \
        find . -type f -print0 | sort -z | xargs -0 sha256sum; \
        dpkg-query -W -f='${Package}=${Version}\n'; \
    } | sha256sum | cut -d ' ' -f 1 > /opt/parallellab/build-fingerprint \
    && dpkg-query -W -f='${Package}=${Version}\n' > /opt/parallellab/packages.txt

ENV HOME=/home/parallellab \
    LANG=C.UTF-8 \
    LC_ALL=C.UTF-8 \
    QT_QPA_PLATFORM=offscreen \
    XDG_CACHE_HOME=/tmp/cache \
    XDG_CONFIG_HOME=/tmp/config \
    XDG_DATA_HOME=/tmp/data \
    XDG_RUNTIME_DIR=/tmp/parallellab-runtime \
    PARALLELLAB_TEST_COMPILER=/usr/bin/g++

USER ${BUILD_UID}:${BUILD_GID}
RUN /usr/local/bin/check-toolchain.sh > /home/parallellab/toolchain.txt \
    && cat /home/parallellab/toolchain.txt

ENTRYPOINT ["/usr/local/bin/container-entrypoint.sh"]
CMD ["build"]
