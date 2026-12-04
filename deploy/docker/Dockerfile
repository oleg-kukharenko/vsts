# deploy/docker/Dockerfile — the one-machine demo in a container.
# Build and run from the repository root:
#   docker build -f deploy/docker/Dockerfile -t vsts-demo .
#   docker run -d --name vsts --privileged --init -p 127.0.0.1:5001:5001 vsts-demo
# See deploy/docker/README.md.
FROM ubuntu:24.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential cmake ninja-build pkg-config git ca-certificates curl sudo bc \
    libavformat-dev libavcodec-dev libavutil-dev libswscale-dev \
    libturbojpeg0-dev libasound2-dev libsdl2-dev libsdl2-ttf-dev zlib1g-dev libyaml-dev \
    libmosquitto-dev qt6-base-dev \
    libgstreamer1.0-dev libgstrtspserver-1.0-dev libgstreamer-plugins-base1.0-dev \
    gstreamer1.0-tools gstreamer1.0-plugins-base gstreamer1.0-plugins-good gstreamer1.0-plugins-bad \
    ffmpeg can-utils mosquitto mosquitto-clients \
    iproute2 kmod libcap2-bin procps psmisc \
 && rm -rf /var/lib/apt/lists/*

ARG GO_VERSION=1.26.3
RUN curl -fsSL "https://go.dev/dl/go${GO_VERSION}.linux-amd64.tar.gz" | tar -C /usr/local -xz
ENV PATH=/usr/local/go/bin:$PATH

# The demo runs as an ordinary user; sudo is used only for vcan0 and setcap.
RUN useradd -m -s /bin/bash vsts && echo 'vsts ALL=(ALL) NOPASSWD:ALL' > /etc/sudoers.d/vsts
COPY --chown=vsts:vsts . /home/vsts/vsts
USER vsts
WORKDIR /home/vsts/vsts

# Build at image time so the container starts in seconds.
RUN cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null \
 && ninja -C build >/dev/null \
 && (cd src/web_server_go && CGO_ENABLED=0 go build -o /home/vsts/vsts/build/telemetry_web_server .)

ENV DEMO_HOST=0.0.0.0 DEMO_SKIP_BUILD=1 DEMO_DIR=/home/vsts/vsts/demo-data
# Created as vsts so the volume is writable by the demo user.
RUN mkdir -p demo-data src/media logs
VOLUME /home/vsts/vsts/demo-data
EXPOSE 5001 8554
ENTRYPOINT ["deploy/docker/entrypoint.sh"]
CMD ["./scripts/demo.sh"]
