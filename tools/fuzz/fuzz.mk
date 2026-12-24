# The programs of run.sh, in build/fuzz: only what has changed is compiled again.
B := build/fuzz
O := tools/fuzz/objects
CC := gcc
CFLAGS := -O2 -g -w -fno-strict-aliasing -fwrapv -no-pie -MMD -MP
obj = $(patsubst %.c,$(B)/%.o,$(1))
GAME := $(call obj,$(filter-out c/spcdriver.c,$(wildcard c/*.c)) $(O)/emu.c)
TESTS := $(call obj,$(filter-out c/tests/harness.c,$(wildcard c/tests/*.c)))
FUZZ := $(call obj,$(O)/fuzz.c)

objects: $(B)/objects $(B)/enemies $(B)/smallbody
caps: $(B)/caps
line: $(B)/line
all: objects caps line
.PHONY: all objects caps line

$(B)/%.o: %.c tools/fuzz/fuzz.mk
	@mkdir -p $(@D)
	@$(CC) $(CFLAGS) -c -o $@ $<
$(B)/objects $(B)/enemies: $(B)/%: $(FUZZ) $(call obj,$(O)/mut_obj.c) $(B)/c/tests/%.o $(GAME)
$(B)/smallbody: $(FUZZ) $(call obj,$(O)/mut_small.c) $(B)/c/tests/smallbody.o $(GAME)
$(B)/caps: $(call obj,tools/fuzz/caps.c) $(TESTS) $(GAME)
$(B)/line: $(call obj,tools/fuzz/line.c c/line.c c/scene.c c/kernel.c c/terrain.c)
$(B)/objects $(B)/enemies $(B)/smallbody $(B)/caps $(B)/line:
	@$(CC) -no-pie -o $@ $^ -Wl,--unresolved-symbols=ignore-all 2>$@.err || { cat $@.err; exit 1; }
-include $(shell find $(B) -name '*.d' 2>/dev/null)
