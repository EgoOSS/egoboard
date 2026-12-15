FROM debian:13-slim@sha256:8aa5a7bf5a1955bddbe7d74fcdd0b91ab30e74362a8b73af672b0481b35b44a0

COPY apt.sources /tmp/egoboard-apt.sources

RUN apt-get \
        -o Dir::Etc::sourcelist=/tmp/egoboard-apt.sources \
        -o Dir::Etc::sourceparts=- \
        -o Acquire::Check-Valid-Until=false \
        update \
    && DEBIAN_FRONTEND=noninteractive apt-get \
        -o Dir::Etc::sourcelist=/tmp/egoboard-apt.sources \
        -o Dir::Etc::sourceparts=- \
        -o Acquire::Check-Valid-Until=false \
        install -y --no-install-recommends \
        build-essential \
        cmake \
        extra-cmake-modules \
        libkf6config-dev \
        libkf6configwidgets-dev \
        libkf6globalaccel-dev \
        libkf6notifications-dev \
        libkf6runner-dev \
        libkf6statusnotifieritem-dev \
        libkf6wallet-dev \
        libkf6widgetsaddons-dev \
        libkf6windowsystem-dev \
        libkf6xmlgui-dev \
        liblayershellqtinterface-dev \
        libpipewire-0.3-dev \
        libsqlite3-dev \
        libsqlcipher-dev \
        libwayland-dev \
        libxtst-dev \
        libzip-dev \
        ninja-build \
        pkg-config \
        qt6-base-dev \
        qt6-declarative-dev \
        qt6-wayland-dev

RUN DEBIAN_FRONTEND=noninteractive apt-get \
        -o Dir::Etc::sourcelist=/tmp/egoboard-apt.sources \
        -o Dir::Etc::sourceparts=- \
        -o Acquire::Check-Valid-Until=false \
        install -y --no-install-recommends \
        kde-style-breeze-data \
        kf6-breeze-icon-theme \
        qt6-svg-plugins
