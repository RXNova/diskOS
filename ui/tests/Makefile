# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 diskOS contributors
# Off-device host tests for diskOS pure-logic modules (arch#5 harness).
# Native x86-64 build with sanitizers + CFG_* paths pointed at a temp dir. Does NOT touch the
# device build (separate dir, separate Makefile). Run: make -C tests run
CC ?= cc
CFLAGS := -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer
TDIR := /tmp/diskos_cfgtest
DEFS := -DCFG_PATH='"$(TDIR)/diskos.conf"' -DCFG_DIR='"$(TDIR)"' \
        -DLEGACY_CONF='"$(TDIR)/nolegacy1"' -DLEGACY_SWIPE='"$(TDIR)/nolegacy2"'

config_test: ../config.c config_test.c ../config.h
	$(CC) $(CFLAGS) $(DEFS) -I.. ../config.c config_test.c -o $@

playstate_test: ../playstate.c playstate_test.c ../playstate.h
	$(CC) $(CFLAGS) -I.. ../playstate.c playstate_test.c -o $@

# macOS names two struct stat fields differently
STAT := $(if $(filter Darwin,$(shell uname)),-Dst_mtim=st_mtimespec -Dst_ctim=st_ctimespec)
AM_SRCS := ../addmusic.c ../musicman.c ../musicdb.c
sqlite3_test.o: ../sqlite3.c
	$(CC) -O1 -w -DSQLITE_DQS=0 -DSQLITE_THREADSAFE=1 -DSQLITE_OMIT_LOAD_EXTENSION -c $< -o $@
addmusic_test: $(AM_SRCS) addmusic_test.c sqlite3_test.o ../addmusic.h ../musicman.h ../musicdb.h ../addmusic_page.h
	$(CC) $(CFLAGS) -Wno-format-truncation -std=gnu11 -D_GNU_SOURCE $(STAT) -DAM_PORTS=18480,18481 -DAM_IDLE_MS=3000 \
	  -DDB_PATH='"/tmp/diskos_amtest.db"' -I.. $(AM_SRCS) addmusic_test.c sqlite3_test.o -o $@ -lpthread -lm

motion_test: ../motion.c motion_test.c ../motion.h
	$(CC) $(CFLAGS) -ffp-contract=off -I.. ../motion.c motion_test.c -o $@ -lm

wifiscan_test: ../wifiscan.c wifiscan_test.c ../wifiscan.h ../wifi.c
	{ cat wifiscan_test.c; sed -n '/^static int wifi_scan_snapshot(/,/^}/p' ../wifi.c; } | \
	    $(CC) $(CFLAGS) -I.. ../wifiscan.c -x c - -o $@

lrc_test: ../lrc.h lrc_test.c
	$(CC) $(CFLAGS) -Wno-unused-function -I.. lrc_test.c -o $@

.PHONY: run clean
run: lrc_test config_test playstate_test motion_test wifiscan_test addmusic_test
	./lrc_test
	./config_test
	@echo "--- playstate ---"
	./playstate_test
	@echo "--- addmusic ---"
	./addmusic_test
	@echo "--- motion ---"
	./motion_test
	@echo "--- wifiscan ---"
	./wifiscan_test

clean:
	rm -f config_test playstate_test motion_test wifiscan_test addmusic_test sqlite3_test.o
	rm -rf *.dSYM
