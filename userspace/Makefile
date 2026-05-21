# MelonOS userspace Makefile
# Drop any .c file into userspace/apps/ and it will be compiled automatically.
# No changes to this Makefile are needed — everything is auto-discovered.
#
# Usage (from repo root):   make        (main Makefile calls userspace first)
#          (from this dir): make        (builds and installs locally)

CC     := gcc
AS     := nasm
LD     := ld

# -I. so apps can do: #include "syscall.h"
CFLAGS := -m64 -std=c11 -ffreestanding -nostdlib \
          -fno-stack-protector -fno-pic -mno-red-zone \
          -fno-unwind-tables -fno-asynchronous-unwind-tables \
          -O2 -Wall -Wextra -I.

LDFLAGS := -T user.ld -nostdlib -static --no-dynamic-linker

BUILD   := ../build/userspace
ASSETS  := ../assets/fs/apps

# ── Auto-discover every .c directly in userspace/ ─────────────────────────────
SRCS  := $(wildcard *.c)
PROGS := $(patsubst %.c,%,$(SRCS))
ELFS  := $(addprefix $(ASSETS)/,$(addsuffix .elf,$(PROGS)))

all: $(ELFS)

# ── Directory guards ──────────────────────────────────────────────────────────

$(BUILD):
	mkdir -p $(BUILD)

$(ASSETS):
	mkdir -p $(ASSETS)

# ── Build rules ───────────────────────────────────────────────────────────────

$(BUILD)/crt0.o: crt0.asm | $(BUILD)
	$(AS) -f elf64 -o $@ $<

$(BUILD)/%.o: %.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@  $<

$(BUILD)/%.elf: $(BUILD)/crt0.o $(BUILD)/%.o | $(BUILD)
	$(LD) $(LDFLAGS) -o $@ $^

$(ASSETS)/%.elf: $(BUILD)/%.elf | $(ASSETS)
	cp $< $@

.PHONY: all clean

clean:
	rm -rf $(BUILD)
	rm -f $(ELFS)
