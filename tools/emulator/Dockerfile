# SPDX-License-Identifier: GPL-3.0-or-later
# Runs the diskOS UI on a computer: native compiler, the tools the UI calls, and nothing of FiiO's.
FROM debian:12-slim
RUN apt-get update && apt-get install -y --no-install-recommends \
        gcc g++ libc6-dev libcrypt-dev make python3 rsync busybox sqlite3 procps \
    && rm -rf /var/lib/apt/lists/*
# ui/Makefile names its compiler $(CROSS)gcc: give it the native one under a prefix
RUN mkdir -p /opt/host && for t in gcc g++ ar strip; do ln -s "/usr/bin/$t" "/opt/host/$t"; done
CMD ["bash", "/repo/tools/emulator/entry.sh"]
