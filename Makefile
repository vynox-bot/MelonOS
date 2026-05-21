TARGET    := melon.img
BUILD     := build
ISO       := melon.iso
ISO_DIR   := $(BUILD)/isoroot
VMDK      := melon.vmdk

STAGE1_BIN := $(BUILD)/stage1.bin
STAGE2_BIN := $(BUILD)/stage2.bin

ENTRY_OBJ    := $(BUILD)/entry.o
EXCEPT_OBJ   := $(BUILD)/exceptions.o
KERN_OBJ     := $(BUILD)/kernel.o
BSOD_OBJ     := $(BUILD)/bsod.o
PMM_OBJ      := $(BUILD)/pmm.o
HEAP_OBJ     := $(BUILD)/heap.o
FB_OBJ       := $(BUILD)/fb.o
FONT_OBJ     := $(BUILD)/font.o
TASKBAR_OBJ  := $(BUILD)/taskbar.o
MOUSE_OBJ    := $(BUILD)/mouse.o
CURSOR_OBJ   := $(BUILD)/cursor.o
STARTMENU_OBJ := $(BUILD)/startmenu.o
DESKTOP_OBJ  := $(BUILD)/desktop.o
WINDOW_OBJ   := $(BUILD)/window.o
ALTTAB_OBJ   := $(BUILD)/alttab.o
KEYBOARD_OBJ := $(BUILD)/keyboard.o
TIMER_OBJ    := $(BUILD)/timer.o
TERMINAL_OBJ := $(BUILD)/terminal.o
SETTINGS_OBJ := $(BUILD)/settings.o
DIAG_OBJ     := $(BUILD)/diagnostics.o
TASKMAN_OBJ  := $(BUILD)/taskman.o
VFS_OBJ      := $(BUILD)/vfs.o
MELONFS_OBJ  := $(BUILD)/melonfs.o
# ── Ring-3 / userspace infrastructure ─────────────────────────────────────
GDT_OBJ          := $(BUILD)/gdt.o
TSS_OBJ          := $(BUILD)/tss.o
SYSCALL_ENTRY_OBJ := $(BUILD)/syscall_entry.o
SYSCALL_HANDLER_OBJ := $(BUILD)/syscall_handler.o
PROCESS_ASM_OBJ  := $(BUILD)/process_asm.o
PROCESS_OBJ      := $(BUILD)/process.o
ELF_OBJ          := $(BUILD)/elf.o
SCHED_OBJ        := $(BUILD)/sched.o
SCHED_ASM_OBJ    := $(BUILD)/sched_asm.o
WAD_OBJ      := $(BUILD)/wad.o
FILES_OBJ    := $(BUILD)/files.o
DOOM_OBJ     := $(BUILD)/doom.o
SHIM_OBJ     := $(BUILD)/doomgeneric_shim.o
STUBS_OBJ    := $(BUILD)/doom_stubs.o
COMPAT_OBJ   := $(BUILD)/doom_compat.o
LONGJMP_OBJ  := $(BUILD)/doom_longjmp.o
DOOM_ISYS_OBJ := $(BUILD)/doom_i_system.o
DOOM_IVID_OBJ := $(BUILD)/doom_i_video.o
DOOMGENERIC_DIR := third_party/doomgeneric/doomgeneric
DOOMGENERIC_SRCS := \
    am_map.c doomdef.c doomgeneric.c doomstat.c dstrings.c \
    d_event.c d_items.c d_iwad.c d_loop.c d_main.c d_mode.c d_net.c \
    dummy.c f_finale.c f_wipe.c g_game.c hu_lib.c hu_stuff.c \
    i_input.c i_scale.c i_timer.c \
    info.c m_argv.c m_bbox.c m_cheat.c m_config.c m_controls.c \
    m_fixed.c m_menu.c m_misc.c m_random.c memio.c mus2mid.c \
    p_ceilng.c p_doors.c p_enemy.c p_floor.c p_inter.c p_lights.c \
    p_map.c p_maputl.c p_mobj.c p_plats.c p_pspr.c p_saveg.c \
    p_setup.c p_sight.c p_spec.c p_switch.c p_telept.c p_tick.c p_user.c \
    r_bsp.c r_data.c r_draw.c r_main.c r_plane.c r_segs.c r_sky.c r_things.c \
    sha1.c sounds.c statdump.c st_lib.c st_stuff.c \
    tables.c v_video.c wi_stuff.c \
    w_checksum.c w_file.c w_file_stdc.c w_main.c w_wad.c z_zone.c
DOOMGENERIC_OBJS := $(patsubst %.c,$(BUILD)/dg_%.o,$(DOOMGENERIC_SRCS))
EDITOR_OBJ   := $(BUILD)/editor.o
REGEDIT_OBJ  := $(BUILD)/regedit.o
IMAGE_OBJ    := $(BUILD)/image.o
SOUND_OBJ    := $(BUILD)/sound.o
AC97_OBJ     := $(BUILD)/ac97.o
ATA_OBJ      := $(BUILD)/ata.o
SCRIPT_OBJ   := $(BUILD)/script.o
MELON_OBJ    := $(BUILD)/melon_ppm.o
RTC_OBJ      := $(BUILD)/rtc.o
TIMEZONE_OBJ := $(BUILD)/timezone.o
PCI_OBJ      := $(BUILD)/pci.o
RTL8139_OBJ  := $(BUILD)/rtl8139.o
NET_OBJ      := $(BUILD)/net.o
DHCP_OBJ     := $(BUILD)/dhcp.o
ARP_OBJ      := $(BUILD)/arp.o
DNS_OBJ      := $(BUILD)/dns.o
TCP_OBJ      := $(BUILD)/tcp.o
BROWSER_OBJ  := $(BUILD)/browser.o
NET_INFO_OBJ := $(BUILD)/net_info.o
TLS_OBJ      := $(BUILD)/tls.o
HTTP_OBJ     := $(BUILD)/http.o
NOTIFY_OBJ   := $(BUILD)/notify.o
CONSOLE_OBJ  := $(BUILD)/console.o
HOST_CC   := gcc
HOST_CFLAGS := -O2 -Wall -Wextra
HOST_EXE  :=
CAT       := cat
TRUNCATE  := truncate
ifeq ($(OS),Windows_NT)
MKDIR := mkdir
RM_RF := cmd /c rmdir /s /q
RM_F  := cmd /c del /f /q
else
MKDIR := mkdir -p
RM_RF := rm -rf
RM_F  := rm -f
endif
ifeq ($(OS),Windows_NT)
HOST_EXE  := .exe
CAT       := C:/msys64/usr/bin/cat.exe
TRUNCATE  := C:/msys64/usr/bin/truncate.exe
QEMU_AUDIO := -audiodev dsound,id=snd0 -machine pc,pcspk-audiodev=snd0 -device AC97,audiodev=snd0
QEMU_ENV  :=
QEMU_PRERUN :=
else
# Detect WSL (kernel version contains "microsoft") — use SDL audio which
# works without a running PulseAudio/PipeWire daemon in WSL2.
UNAME_R := $(shell uname -r)
ifneq ($(findstring microsoft,$(UNAME_R)),)
# WSL2: no audio by default (use AUDIO=1 to enable: make run AUDIO=1)
ifeq ($(AUDIO),1)
QEMU_AUDIO   := -audiodev pa,id=snd0 -machine pc,pcspk-audiodev=snd0 -device AC97,audiodev=snd0
QEMU_ENV     := env -u PULSE_SERVER
QEMU_PRERUN  := env -u PULSE_SERVER pulseaudio --start --daemonize=yes --exit-idle-time=-1 2>/dev/null; true &&
else
QEMU_AUDIO   :=
QEMU_ENV     :=
QEMU_PRERUN  :=
endif
else
QEMU_AUDIO   := -audiodev pa,id=snd0 -machine pc,pcspk-audiodev=snd0 -device AC97,audiodev=snd0
QEMU_ENV     :=
QEMU_PRERUN  :=
endif
endif
KERNEL_LOAD_TOOL := $(BUILD)/kernel_load_params$(HOST_EXE)
KERNEL_LOAD_INC := $(BUILD)/kernel_load.inc
EMBED_AUDIO_TOOL := $(BUILD)/embed_audio$(HOST_EXE)
MKMELONFS_TOOL   := $(BUILD)/mkmelonfs$(HOST_EXE)
AUDIO_MP3    := assets/startup2.mp3
AUDIO_RAW    := assets/startup2.raw
AUDIO_LBA    := 2048
FS_DIR       := assets/fs
FS_LBA       := 4096
KERN_ELF  := $(BUILD)/kernel.elf
KERN_BIN  := $(BUILD)/kernel.bin

AS        := nasm
CC        := gcc
LD        := ld
OBJCOPY   := objcopy
KERNEL_INC := -Ikernel/core -Ikernel/memory -Ikernel/fs -Ikernel/drivers -Ikernel/ui -Ikernel/apps -Ikernel/net

# -mno-red-zone: kernel must not rely on the 128-byte red zone (interrupts trample it)
# -mno-mmx/-sse: avoid SSE instructions that need FXSAVE context (not set up yet)
# -fno-pic / -fno-stack-protector: no runtime support in a freestanding kernel
CFLAGS    := -m64 -std=c11 -ffreestanding -fno-stack-protector \
             -fno-pic -mno-red-zone -mno-mmx -mno-sse -mno-sse2 \
			 -fno-unwind-tables -fno-asynchronous-unwind-tables \
			 -O2 -Wall -Wextra $(KERNEL_INC)
DOOM_CFLAGS := -m64 -std=c11 -ffreestanding -fno-stack-protector \
               -fno-pic -mno-red-zone \
               -fno-unwind-tables -fno-asynchronous-unwind-tables \
               -O2 -Wall -Wextra $(KERNEL_INC) \
               -I$(DOOMGENERIC_DIR) \
               -DMELONOS \
               -DMELONOS_DOOM_ENGINE_LINKED \
               -Wno-unused-parameter -Wno-missing-field-initializers

.PHONY: all iso vmdk run run-iso clean

all: userspace $(TARGET)

# Build userspace ELFs and install them into assets/fs/apps/ before mkmelonfs.
.PHONY: userspace
userspace:
	$(MAKE) -C userspace

# ── Final disk image: stage1 + stage2 + kernel, padded to 32 MiB ─
$(TARGET): $(STAGE1_BIN) $(STAGE2_BIN) $(KERN_BIN) $(EMBED_AUDIO_TOOL) $(AUDIO_RAW) $(MKMELONFS_TOOL)
	$(CAT) $(STAGE1_BIN) $(STAGE2_BIN) $(KERN_BIN) > $@
	$(TRUNCATE) -s 32M $@
	$(EMBED_AUDIO_TOOL) $@ $(AUDIO_RAW) $(AUDIO_LBA)
	$(MKMELONFS_TOOL) $@ $(FS_DIR) $(FS_LBA)
$(STAGE1_BIN): boot/stage1.asm | $(BUILD)
	$(AS) -f bin -o $@ $<

# ── Decode startup MP3 → raw stereo 16-bit 48 kHz PCM ───────────────────
$(AUDIO_RAW): $(AUDIO_MP3)
	python -c "\
import struct,math,sys; rate=48000; dur=2; \
s=[];t=lambda i,f:math.sin(2*math.pi*f*i/rate); \
[s.extend([max(-32767,min(32767,int(12000*min(i/rate/0.05,1)*min((dur-i/rate)/0.1,1)*(t(i,523)+0.5*t(i,659)+0.3*t(i,784)))))*x for x in (1,1)]) for i in range(rate*dur)]; \
open('$(AUDIO_RAW)','wb').write(struct.pack('<'+'h'*len(s),*s))"

# ── Stage 2: VBE + PM + LM loader (exactly 8 sectors = 4 KiB) ───
$(STAGE2_BIN): boot/stage2.asm $(KERNEL_LOAD_INC) | $(BUILD)
	$(AS) -I$(BUILD)/ -f bin -o $@ $<

# ── Kernel assembly entry stub ───────────────────────────────────────────
$(ENTRY_OBJ): kernel/core/entry.asm | $(BUILD)
	$(AS) -f elf64 -o $@ $<

# ── CPU exception stubs (IDT) ─────────────────────────────────────────────
$(EXCEPT_OBJ): kernel/core/exceptions.asm | $(BUILD)
	$(AS) -f elf64 -o $@ $<

# ── Kernel C translation unit ────────────────────────────────────────────
$(KERN_OBJ): kernel/core/kernel.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BSOD_OBJ): kernel/core/bsod.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(PMM_OBJ): kernel/memory/pmm.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(HEAP_OBJ): kernel/memory/heap.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(FB_OBJ): kernel/drivers/fb.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(FONT_OBJ): kernel/drivers/font.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(TASKBAR_OBJ): kernel/ui/taskbar.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(MOUSE_OBJ): kernel/drivers/mouse.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(CURSOR_OBJ): kernel/drivers/cursor.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(STARTMENU_OBJ): kernel/ui/startmenu.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(DESKTOP_OBJ): kernel/ui/desktop.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(WINDOW_OBJ): kernel/ui/window.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(ALTTAB_OBJ): kernel/ui/alttab.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(KEYBOARD_OBJ): kernel/drivers/keyboard.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(TIMER_OBJ): kernel/drivers/timer.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(TERMINAL_OBJ): kernel/apps/terminal.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(SETTINGS_OBJ): kernel/apps/settings.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(DIAG_OBJ): kernel/apps/diagnostics.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(TASKMAN_OBJ): kernel/apps/taskman.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(VFS_OBJ): kernel/fs/vfs.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(MELONFS_OBJ): kernel/fs/melonfs.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(KERNEL_LOAD_TOOL): tools/kernel_load_params.c | $(BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -o $@ $<

$(EMBED_AUDIO_TOOL): tools/embed_audio.c | $(BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -o $@ $<

$(MKMELONFS_TOOL): tools/mkmelonfs.c | $(BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -o $@ $<

$(KERNEL_LOAD_INC): $(KERNEL_LOAD_TOOL) $(KERN_BIN) | $(BUILD)
	$(KERNEL_LOAD_TOOL) $(KERN_BIN) $@

$(WAD_OBJ): kernel/fs/wad.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(FILES_OBJ): kernel/apps/files.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(DOOM_OBJ): kernel/apps/doom.c | $(BUILD)
	$(CC) $(DOOM_CFLAGS) -c -o $@ $<

$(SHIM_OBJ): kernel/apps/doomgeneric_shim.c | $(BUILD)
	$(CC) $(DOOM_CFLAGS) -c -o $@ $<

$(STUBS_OBJ): kernel/apps/doom_stubs.c | $(BUILD)
	$(CC) $(DOOM_CFLAGS) -c -o $@ $<

$(COMPAT_OBJ): kernel/apps/doom_compat.c | $(BUILD)
	$(CC) $(DOOM_CFLAGS) -c -o $@ $<

$(DOOM_ISYS_OBJ): kernel/apps/doom_i_system.c | $(BUILD)
	$(CC) $(DOOM_CFLAGS) -c -o $@ $<

$(DOOM_IVID_OBJ): kernel/apps/doom_i_video.c | $(BUILD)
	$(CC) $(DOOM_CFLAGS) -c -o $@ $<

$(LONGJMP_OBJ): kernel/apps/doom_longjmp.asm | $(BUILD)
	$(AS) -f elf64 -o $@ $<

$(BUILD)/dg_%.o: $(DOOMGENERIC_DIR)/%.c | $(BUILD)
	$(CC) $(DOOM_CFLAGS) -c -o $@ $<

$(EDITOR_OBJ): kernel/apps/editor.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(REGEDIT_OBJ): kernel/apps/regedit.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(IMAGE_OBJ): kernel/drivers/image.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(SOUND_OBJ): kernel/drivers/sound.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(AC97_OBJ): kernel/drivers/ac97.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(ATA_OBJ): kernel/drivers/ata.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(SCRIPT_OBJ): kernel/apps/script.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(MELON_OBJ): kernel/drivers/melon_ppm.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(RTC_OBJ): kernel/drivers/rtc.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(TIMEZONE_OBJ): kernel/apps/timezone.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(PCI_OBJ): kernel/drivers/pci.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(RTL8139_OBJ): kernel/drivers/rtl8139.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(NET_OBJ): kernel/net/net.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(DHCP_OBJ): kernel/net/dhcp.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(ARP_OBJ): kernel/net/arp.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(DNS_OBJ): kernel/net/dns.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(TCP_OBJ): kernel/net/tcp.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BROWSER_OBJ): kernel/apps/browser.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(NET_INFO_OBJ): kernel/apps/net_info.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(TLS_OBJ): kernel/net/tls.c | $(BUILD)
	$(CC) $(CFLAGS) -mno-stack-arg-probe -fno-builtin -c -o $@ $<

$(HTTP_OBJ): kernel/net/http.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(NOTIFY_OBJ): kernel/ui/notify.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(CONSOLE_OBJ): kernel/ui/console.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(GDT_OBJ): kernel/core/gdt.asm | $(BUILD)
	$(AS) -f elf64 -o $@ $<

$(TSS_OBJ): kernel/core/tss.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(SYSCALL_ENTRY_OBJ): kernel/core/syscall_entry.asm | $(BUILD)
	$(AS) -f elf64 -o $@ $<

$(SYSCALL_HANDLER_OBJ): kernel/core/syscall_handler.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(PROCESS_ASM_OBJ): kernel/core/process_asm.asm | $(BUILD)
	$(AS) -f elf64 -o $@ $<

$(PROCESS_OBJ): kernel/core/process.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(ELF_OBJ): kernel/core/elf.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(SCHED_OBJ): kernel/core/sched.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(SCHED_ASM_OBJ): kernel/core/sched_asm.asm | $(BUILD)
	$(AS) -f elf64 -o $@ $<

# ── Link ELF at virtual/physical 0x10000 ───────────────────────────────────
KERN_OBJS := $(ENTRY_OBJ) $(EXCEPT_OBJ) $(KERN_OBJ) $(BSOD_OBJ) $(PMM_OBJ) $(HEAP_OBJ) $(FB_OBJ) $(FONT_OBJ) $(TASKBAR_OBJ) $(MOUSE_OBJ) $(CURSOR_OBJ) $(STARTMENU_OBJ) $(DESKTOP_OBJ) $(WINDOW_OBJ) $(KEYBOARD_OBJ) $(TIMER_OBJ) $(TERMINAL_OBJ) $(SETTINGS_OBJ) $(DIAG_OBJ) $(VFS_OBJ) $(MELONFS_OBJ) $(WAD_OBJ) $(FILES_OBJ) $(DOOM_OBJ) $(SHIM_OBJ) $(STUBS_OBJ) $(COMPAT_OBJ) $(DOOM_ISYS_OBJ) $(DOOM_IVID_OBJ) $(LONGJMP_OBJ) $(DOOMGENERIC_OBJS) $(EDITOR_OBJ) $(REGEDIT_OBJ) $(IMAGE_OBJ) $(SOUND_OBJ) $(AC97_OBJ) $(ATA_OBJ) $(SCRIPT_OBJ) $(RTC_OBJ) $(TIMEZONE_OBJ) $(PCI_OBJ) $(RTL8139_OBJ) $(NET_OBJ) $(DHCP_OBJ) $(ARP_OBJ) $(DNS_OBJ) $(TCP_OBJ) $(TLS_OBJ) $(HTTP_OBJ) $(BROWSER_OBJ) $(NET_INFO_OBJ) $(NOTIFY_OBJ) $(CONSOLE_OBJ) $(GDT_OBJ) $(TSS_OBJ) $(SYSCALL_ENTRY_OBJ) $(SYSCALL_HANDLER_OBJ) $(PROCESS_ASM_OBJ) $(PROCESS_OBJ) $(ELF_OBJ) $(SCHED_OBJ) $(SCHED_ASM_OBJ) $(TASKMAN_OBJ) $(ALTTAB_OBJ)
$(KERN_ELF): $(KERN_OBJS) kernel/core/linker.ld
	$(LD) -T kernel/core/linker.ld -nostdlib -o $@ $(KERN_OBJS)

# ── Strip ELF headers → flat binary that the bootloader simply jumps to ──
$(KERN_BIN): $(KERN_ELF)
	$(OBJCOPY) -O binary $< $@

$(BUILD):
	$(MKDIR) $(BUILD)

# Launch in QEMU.  — pin the guest framebuffer at exactly 1 guest
#    pixel = 1 host pixel (no window scaling).  This keeps PS/2 mouse deltas 1:1
#    with physical mouse motion regardless of your monitor resolution.
#    In fullscreen the content is centred with black borders instead of stretched.
#
#    If GTK is unavailable, fall back to:  -display sdl
#
#  To grab/release the mouse inside QEMU:  Ctrl+Alt+G
run: $(TARGET)
	$(QEMU_PRERUN) $(QEMU_ENV) qemu-system-x86_64 \
	    -drive format=raw,file=$(TARGET) \
	    -m 1G \
	    -cpu qemu64,rdrand=on \
	    -display gtk,zoom-to-fit=off \
	    -netdev user,id=net0 -device rtl8139,netdev=net0 \
	    -object filter-dump,id=f1,netdev=net0,file=/tmp/dhcp.pcap \
	    $(QEMU_AUDIO)
	@touch $(TARGET) 2>/dev/null || true

# ── Debug run: disable reboot-on-triple-fault and log CPU resets ─────────
# Differences from 'run':
#   -no-reboot          : stop instead of resetting on triple fault
#   -no-shutdown        : same for shutdown
#   -d cpu_reset        : print CPU state to stderr on every reset/triple fault
#   -D /tmp/qemu.log    : write debug log to /tmp/qemu.log instead of stderr
#   -serial stdio       : show serial output in terminal (useful if you add outb to 0x3F8)
# Usage:  make debug
debug: $(TARGET)
	$(QEMU_PRERUN) $(QEMU_ENV) qemu-system-x86_64 \
	    -drive format=raw,file=$(TARGET) \
	    -m 1G \
	    -display gtk,zoom-to-fit=off \
	    -netdev user,id=net0 -device rtl8139,netdev=net0 \
	    -no-reboot -no-shutdown \
	    -d int,cpu,cpu_reset \
	    -D /tmp/qemu.log \
	    $(QEMU_AUDIO)
	@touch $(TARGET) 2>/dev/null || true

# ── GDB debug run — starts QEMU frozen, waiting for GDB to connect ────────
# Terminal 1:  make gdb-srv      (starts QEMU, halted, no QEMU audio)
# Terminal 2:  make gdb-client   (attaches GDB, sets hardware watchpoint)
# GDB breaks the instant anything writes to s_win at 0xb7700.
gdb-srv: $(TARGET)
	$(QEMU_PRERUN) $(QEMU_ENV) qemu-system-x86_64 \
	    -drive format=raw,file=$(TARGET) \
	    -m 1G \
	    -display gtk,zoom-to-fit=off \
	    -netdev user,id=net0 -device rtl8139,netdev=net0 \
	    -no-reboot -no-shutdown \
	    -gdb tcp::1234 -S

gdb-client:
	gdb \
	    -ex "set architecture i386:x86-64" \
	    -ex "target remote :1234" \
	    -ex "watch *(long long*)0xb7700" \
	    -ex "commands" \
	    -ex "  echo === WRITE TO 0xb7700 ===\n" \
	    -ex "  backtrace 8" \
	    -ex "  info registers rax rip rdi rsi rbp rsp" \
	    -ex "  x/8xb 0xb7700" \
	    -ex "  continue" \
	    -ex "end" \
	    -ex "continue"

clean:
	-$(RM_RF) $(BUILD)
	-$(RM_F) $(TARGET) $(ISO) $(VMDK)

# ── VMDK — attach as a virtual hard disk in VirtualBox ──────────────────
#
# This is the recommended way to run MelonOS in VirtualBox.
# Create a new VM in VirtualBox:
#   Machine type  : Other / Other (64-bit)
#   Base memory   : 64 MB or more
#   System > Motherboard > Enable EFI: OFF
#   Storage       : attach melon.vmdk as a SATA / IDE hard disk (not CD-ROM)
#   Display       : Video memory 16 MB, Graphics controller: VMSVGA or VBoxVGA
#
# Requires: qemu-img  (apt install qemu-utils)
#
vmdk: $(VMDK)

$(VMDK): $(TARGET)
	# Expand to 64 MB so the VMDK has standard CHS geometry for VirtualBox
	cp $(TARGET) $(BUILD)/melon_vbox.img
	truncate -s 64M $(BUILD)/melon_vbox.img
	qemu-img convert -f raw -O vmdk $(BUILD)/melon_vbox.img $@
	rm -f $(BUILD)/melon_vbox.img
	@echo ""
	@echo "VirtualBox disk ready: $@"
	@echo "  1. Create a new VM: Other / Other (64-bit), EFI OFF"
	@echo "  2. Storage: attach $(VMDK) as a hard disk (SATA or IDE)"
	@echo "  3. Display: VBoxVGA or VMSVGA, 16 MB video memory"
	@echo ""

# ── ISO (El Torito no-emulation) ──────────────────────────────────────────
# Embeds the raw disk image as the El Torito boot image.
# QEMU/SeaBIOS intercepts INT 13h AH=42h calls and reads sectors directly
# from the embedded image, so the two-stage bootloader works unchanged.
#
# Requires: xorriso   (apt install xorriso)
#
iso: $(ISO)

$(ISO): $(TARGET) | $(BUILD)
	mkdir -p $(ISO_DIR)
	cp $(TARGET) $(ISO_DIR)/boot.img
	xorriso -as mkisofs \
	    -o $@ \
	    -b boot.img \
	    -no-emul-boot \
	    -boot-load-size 4 \
	    $(ISO_DIR)
	@echo "ISO image ready: $@"

# Boot from the ISO in QEMU (uses -cdrom instead of -drive).
run-iso: $(ISO)
	qemu-system-x86_64 \
	    -cdrom $(ISO) \
	    -display gtk,zoom-to-fit=off
