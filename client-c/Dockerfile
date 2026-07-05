FROM debian:bookworm-slim AS builder

RUN apt-get update && apt-get install -y --no-install-recommends \
        gcc \
        libc6-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /build
COPY client.c .

RUN gcc -O2 -Wall -o client client.c -lpthread

# ── Runtime ───────────────────────────────────────────────────────────────────
FROM debian:bookworm-slim

WORKDIR /app
COPY --from=builder /build/client .

CMD ["./client"]