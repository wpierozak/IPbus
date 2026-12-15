FROM almalinux:9-minimal AS builder

RUN microdnf install -y epel-release && \
    microdnf --enablerepo=crb install -y \
        gcc-c++ \
        cmake \
        make \
        git \
        asio-devel \
        spdlog-devel && \
    microdnf clean all && \
    rm -rf /var/cache/yum /var/cache/dnf

WORKDIR /src

COPY CMakeLists.txt ./
COPY inc/ ./inc/
COPY src/ ./src/

RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && \
    cmake --build build -j"$(nproc)"
