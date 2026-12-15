FROM almalinux:9-minimal AS builder

RUN microdnf install -y epel-release && \
    microdnf --enablerepo=crb install -y \
        gcc-toolset-13-gcc-c++ \
        cmake \
        make \
        git \
        asio-devel \
        spdlog-devel && \
    microdnf clean all && \
    rm -rf /var/cache/yum /var/cache/dnf

ENV PATH="/opt/rh/gcc-toolset-13/root/usr/bin:${PATH}"

WORKDIR /src

COPY CMakeLists.txt ./
COPY inc/ ./inc/
COPY src/ ./src/
COPY cli/ ./cli/

RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DIPBUS_BUILD_CLI=ON && \
    cmake --build build -j"$(nproc)"
