# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 diskOS contributors
# Off-device host tests for diskOS pure-logic modules (arch#5 harness).
# Native x86-64 build with sanitizers + CFG_* paths pointed at a temp dir. Does NOT touch the
# device build (separate dir, separate Makefile). Run: make -C tests run
CC ?= cc
CFLAGS := -g -O1 -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer
TDIR := /tmp/diskos_cfgtest
DEFS := -DCFG_PATH='"$(TDIR)/diskos.conf"' -DCFG_DIR='"$(TDIR)"' \
        -DLEGACY_CONF='"$(TDIR)/nolegacy1"' -DLEGACY_SWIPE='"$(TDIR)/nolegacy2"'

config_test: ../config.c config_test.c ../config.h
	$(CC) $(CFLAGS) $(DEFS) -I.. ../config.c config_test.c -o $@

playstate_test: ../playstate.c playstate_test.c ../playstate.h
	$(CC) $(CFLAGS) -I.. ../playstate.c playstate_test.c -o $@

addmusic_test: ../addmusic.c addmusic_test.c ../addmusic.h ../addmusic_page.h
	$(CC) $(CFLAGS) -std=gnu11 -D_GNU_SOURCE -DAM_PORTS=18480,18481 -DAM_IDLE_MS=3000 -I.. ../addmusic.c addmusic_test.c -o $@ -lpthread

.PHONY: run clean
run: config_test playstate_test addmusic_test
	./config_test
	@echo "--- playstate ---"
	./playstate_test
	@echo "--- addmusic ---"
	./addmusic_test

clean:
	rm -f config_test playstate_test addmusic_test
