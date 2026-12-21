# SPDX-License-Identifier: GPL-3.0-or-later
# Builds the unmodified UI sources for this computer's CPU, with ui/Makefile's own source list and flags.
# Run by entry.sh on a copy of the tree: make -f tools/emulator/build.mk CROSS=/opt/host/ ... emulator
EMU := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
include $(EMU)/../../ui/Makefile

OUT ?= /build/out
ARCH := $(patsubst arm64,aarch64,$(shell uname -m))
EMBED := python3 -I -B $(AUDIODEC_TOOL) image --arch $(ARCH)

.PHONY: emulator
emulator: $(OUT)/mq_ui $(OUT)/shim.so $(OUT)/mq_player

$(OUT)/shim.so: $(EMU)/shim.c
	@mkdir -p $(OUT)
	gcc -O2 -Wall -Wextra -shared -fPIC -o $@ $< -ldl
$(OUT)/mq_player: $(EMU)/player.c $(filter %/sqlite3.o,$(OBJS))
	@mkdir -p $(OUT)
	gcc -O2 -Wall -Wextra -I$(APP) -o $@ $^ -lrt -lm -lpthread -ldl

# The decoder that needs FiiO's libraries is replaced by one that always fails: it only feeds Beam (Cast / AirPlay).
$(OUT)/audiodec.raw: $(AUDIODEC_TOOL)
	@mkdir -p $(OUT)
	echo 'int main(void){ return 1; }' | gcc -Os -x c -o $(OUT)/audiodec -
	$(EMBED) $(OUT)/audiodec $@
# The cover helper is the real one, for this CPU.
$(OUT)/artdec.raw: $(APP)/tools/diskos_artdec.c $(AUDIODEC_TOOL) $(TLS_LIBS)
	@mkdir -p $(OUT)
	gcc -O2 -s -I$(APP) $(TLS_FLAGS) -o $(OUT)/artdec $< $(DEP_OUT)/$(TLS_ARCH)/libmbedcrypto.a -lm
	$(EMBED) --kind artdec $(OUT)/artdec $@
$(OUT)/audiodec.o: $(APP)/audio_stock_image.S $(OUT)/audiodec.raw
	gcc -c -I$(APP) -DAUDIO_STOCK_IMAGE_RAW='"$(OUT)/audiodec.raw"' $< -o $@
$(OUT)/artdec.o: $(APP)/artdec_image.S $(OUT)/artdec.raw
	gcc -c -I$(APP) -DARTDEC_IMAGE_RAW='"$(OUT)/artdec.raw"' $< -o $@

$(OUT)/mq_ui: $(SENDER_LIBS) $(OBJS) $(OUT)/audiodec.o $(OUT)/artdec.o $(HB_LIB) $(DEP_OUT)/mipsel/libfreetype.a $(TLS_LIBS) $(SB_LIB)
	@$(MAKE) --no-print-directory -f $(APP)/Makefile check-theme
	g++ $(LDFLAGS) -o $@ $(OBJS) $(OUT)/audiodec.o $(OUT)/artdec.o $(LDLIBS) -lcrypt
