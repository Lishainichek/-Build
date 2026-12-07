FROM debian:bookworm-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates cmake g++ make libarchive-dev \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY CMakeLists.txt ./
COPY src/ src/
COPY third_party/ third_party/
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j 2

FROM debian:bookworm-slim AS runtime
WORKDIR /app
ENV PORT=8080 BIND_ADDRESS=0.0.0.0 DATA_DIR=/data LANG=C.UTF-8
EXPOSE 8080

FROM runtime AS store
COPY --from=build /app/build/store /app/store
ENTRYPOINT ["/app/store"]

FROM runtime AS analyze
RUN apt-get update && apt-get install -y --no-install-recommends libarchive13 \
    && rm -rf /var/lib/apt/lists/*
COPY --from=build /app/build/analyze /app/analyze
ENTRYPOINT ["/app/analyze"]

FROM runtime AS gateway
ENV WEB_DIR=/app/web
COPY --from=build /app/build/gateway /app/gateway
COPY web/ /app/web/
ENTRYPOINT ["/app/gateway"]
