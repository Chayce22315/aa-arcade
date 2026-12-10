# spindle_relay in a container (docs/ONLINE.md "Hosting a relay"). Build from the repository root:
#
#   docker build -f server/relay/Dockerfile -t spindle-relay .
#   docker run --rm -p 47100:47100/udp spindle-relay
#
# Debian trixie rather than bookworm: the code uses std::format, which bookworm's GCC 12 lacks.

FROM debian:trixie-slim AS build
RUN apt-get update \
 && apt-get install -y --no-install-recommends cmake ninja-build g++ \
 && rm -rf /var/lib/apt/lists/*
WORKDIR /src
# Only what the relay's targets need (the core library embeds data/ at build time).
COPY CMakeLists.txt CMakePresets.json ./
COPY cmake cmake
COPY third_party third_party
COPY data data
COPY src src
COPY server server
RUN cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DSPINDLE_BUILD_GAME=OFF -DSPINDLE_BUILD_TESTS=OFF -DSPINDLE_BUILD_RELAY=ON \
 && cmake --build build --target spindle_relay \
 && strip build/spindle_relay

FROM debian:trixie-slim
RUN useradd --system --no-create-home --shell /usr/sbin/nologin relay
COPY --from=build /src/build/spindle_relay /usr/local/bin/spindle_relay
USER relay
EXPOSE 47100/udp
STOPSIGNAL SIGTERM
ENTRYPOINT ["/usr/local/bin/spindle_relay"]
CMD ["--port", "47100"]
