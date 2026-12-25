CC ?= cc
.DEFAULT_GOAL := all
CFLAGS ?= -O2
CPPFLAGS ?=

SDL3_CFLAGS ?= $(shell pkg-config --cflags sdl3)
SDL3_LIBS ?= $(shell pkg-config --libs sdl3)

ifeq ($(shell uname -s),Darwin)
GC_SECTIONS_LDFLAGS = -Wl,-dead_strip
else
GC_SECTIONS_LDFLAGS = -Wl,--gc-sections
endif

TESTS = test-cpu test-mmu test-mem test-cartridge test-cia test-sid test-config test-frame-pacer test-joyport test-c128-keyboard test-mos6502dis test-gifcap test-videocap test-d64 test-d64-save test-disk-formats test-drive test-drive1571cr test-drive-monitor test-tape test-gcr-drive test-gcr-write test-via6522 test-iec-bus test-prg-drive test-vdrive-blocks test-overlay test-display-footer test-leds test-vic test-vdc test-snapshot
TESTS += test-drive-warp
TESTS += test-machine-clock test-drive1581 test-wd1770
TESTS += test-real-drives test-wd1770-write
TESTS += test-reu
TESTS += test-picotron128

MACHINE_SOURCES = $(addprefix ../src/,c128.c cpu.c mem.c reu.c picotron128.c mmu.c vic.c vdc.c \
    cia.c sid.c z80.c kbd.c joyport.c tape.c drive.c drive1571cr.c drive_cpu6502.c \
    drive1581.c wd1770.c \
    disk_image.c virtual_drive.c gcr_drive.c via6522.c iec_bus.c \
    drive_monitor.c config.c vice/maincpu.c vice/interrupt.c)
test-machine-clock: test_machine_clock.c $(MACHINE_SOURCES) $(wildcard ../src/*.h) ../src/vice/6510core.c ../src/paste.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL3_CFLAGS) -std=gnu11 -Wall -Wextra \
		-ffunction-sections -fdata-sections $(GC_SECTIONS_LDFLAGS) -I../src \
		test_machine_clock.c $(MACHINE_SOURCES) ../src/paste.c $(SDL3_LIBS) -lm -o $@

.PHONY: all check clean

all: $(TESTS)

# These tests embed Display/C128 or consume the VDC framebuffer dimensions.
test-c128-keyboard test-overlay test-vdc test-snapshot: ../src/display.h
test-c128-keyboard test-overlay test-drive-warp test-snapshot: ../src/reu.h
test-overlay: ../src/reu.c
test-c128-keyboard test-overlay test-drive test-prg-drive test-drive-warp test-snapshot: ../src/config.h
test-c128-keyboard test-overlay test-drive-warp test-snapshot: ../src/c128.h ../src/drive1571cr.h ../src/drive_cpu6502.h ../src/drive1581.h ../src/wd1770.h ../src/iec_bus.h

test-cpu: test_cpu.c ../src/cpu.c ../src/cpu.h ../src/vice/maincpu.c ../src/vice/interrupt.c ../src/vice/6510core.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=gnu11 -Wall -Wextra -I../src \
		test_cpu.c ../src/cpu.c ../src/vice/maincpu.c ../src/vice/interrupt.c -lm -o $@

test-mmu: test_mmu.c ../src/mmu.c ../src/mmu.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_mmu.c ../src/mmu.c -o $@

test-mem: test_mem.c ../src/mem.c ../src/mem.h ../src/mmu.c ../src/mmu.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_mem.c ../src/mem.c ../src/mmu.c -o $@

test-cartridge: test_cartridge.c ../src/cartridge.c ../src/cartridge.h ../src/mem.c ../src/mmu.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=gnu11 -Wall -Wextra -I../src \
		test_cartridge.c ../src/cartridge.c ../src/mem.c ../src/mmu.c -o $@

test-cia: test_cia.c ../src/cia.c ../src/cia.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_cia.c ../src/cia.c -o $@

test-sid: test_sid.c ../src/sid.c ../src/sid.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_sid.c ../src/sid.c -lm -o $@

test-config: test_config.c ../src/config.c ../src/config.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_config.c ../src/config.c -o $@

test-frame-pacer: test_frame_pacer.c ../src/frame_pacer.c ../src/frame_pacer.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_frame_pacer.c ../src/frame_pacer.c -o $@

test-drive-warp: test_drive_warp.c ../src/c128.c ../src/c128.h ../src/display.h ../src/frame_pacer.c ../src/frame_pacer.h ../src/config.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL3_CFLAGS) -std=gnu11 -Wall -Wextra \
		-ffunction-sections -fdata-sections $(GC_SECTIONS_LDFLAGS) -I../src \
		test_drive_warp.c ../src/c128.c ../src/frame_pacer.c ../src/config.c $(SDL3_LIBS) -o $@

test-joyport: test_joyport.c ../src/joyport.c ../src/joyport.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_joyport.c ../src/joyport.c -o $@

test-c128-keyboard: test_c128_keyboard.c ../src/c128.c ../src/kbd.c ../src/vdc.c ../src/mmu.c ../src/mem.c ../src/reu.c ../src/vic.c ../src/c128.h ../src/kbd.h ../src/vdc.h ../src/mmu.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL3_CFLAGS) -std=gnu11 -Wall -Wextra \
		-ffunction-sections -fdata-sections $(GC_SECTIONS_LDFLAGS) -I../src \
		test_c128_keyboard.c ../src/c128.c ../src/kbd.c ../src/vdc.c ../src/mmu.c ../src/mem.c ../src/reu.c ../src/vic.c $(SDL3_LIBS) -o $@

test-mos6502dis: test_mos6502dis.c ../src/mos6502dis.c ../src/mos6502dis.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_mos6502dis.c ../src/mos6502dis.c -o $@

test-gifcap: test_gifcap.c ../src/gifcap.c ../src/gifcap.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_gifcap.c ../src/gifcap.c -o $@

test-videocap: test_videocap.c ../src/videocap.c ../src/videocap.h ../src/gifcap.c ../src/gifcap.h ../src/display.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL3_CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_videocap.c ../src/videocap.c ../src/gifcap.c -o $@

test-d64: test_d64.c ../src/disk_image.c ../src/disk_image.h ../src/virtual_drive.c ../src/virtual_drive.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_d64.c ../src/disk_image.c ../src/virtual_drive.c -o $@

test-d64-save: test_d64_save.c ../src/disk_image.c ../src/disk_image.h ../src/virtual_drive.c ../src/virtual_drive.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_d64_save.c ../src/disk_image.c ../src/virtual_drive.c -o $@

test-disk-formats: test_disk_formats.c ../src/disk_image.c ../src/disk_image.h ../src/virtual_drive.c ../src/virtual_drive.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_disk_formats.c ../src/disk_image.c ../src/virtual_drive.c -o $@

test-drive: test_drive.c ../src/drive.c ../src/drive.h ../src/disk_image.c ../src/disk_image.h ../src/virtual_drive.c ../src/virtual_drive.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL3_CFLAGS) -std=gnu11 -Wall -Wextra -I../src \
		test_drive.c ../src/drive.c ../src/disk_image.c ../src/virtual_drive.c -o $@

test-drive1571cr: test_drive1571cr.c ../src/drive1571cr.c ../src/drive_cpu6502.c ../src/drive1571cr.h ../src/gcr_drive.c ../src/gcr_drive.h ../src/disk_image.c ../src/via6522.c ../src/via6522.h ../src/cia.c ../src/cia.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_drive1571cr.c ../src/drive1571cr.c ../src/drive_cpu6502.c ../src/gcr_drive.c ../src/disk_image.c ../src/via6522.c ../src/cia.c -o $@

test-drive-monitor: test_drive_monitor.c ../src/drive_monitor.c ../src/drive_monitor.h ../src/drive_sound_samples.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_drive_monitor.c ../src/drive_monitor.c -lm -o $@

test-tape: test_tape.c ../src/tape.c ../src/tape.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=gnu11 -Wall -Wextra -I../src \
		test_tape.c ../src/tape.c -lm -o $@

test-gcr-drive: test_gcr_drive.c ../src/gcr_drive.c ../src/gcr_drive.h ../src/disk_image.c ../src/via6522.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_gcr_drive.c ../src/gcr_drive.c ../src/disk_image.c ../src/via6522.c -o $@

test-gcr-write: test_gcr_write.c ../src/gcr_drive.c ../src/gcr_drive.h ../src/disk_image.c ../src/via6522.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_gcr_write.c ../src/gcr_drive.c ../src/disk_image.c ../src/via6522.c -o $@

test-via6522: test_via6522.c ../src/via6522.c ../src/via6522.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_via6522.c ../src/via6522.c -o $@

test-iec-bus: test_iec_bus.c ../src/iec_bus.c ../src/iec_bus.h ../src/via6522.c ../src/via6522.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_iec_bus.c ../src/iec_bus.c ../src/via6522.c -o $@

test-prg-drive: test_prg_drive.c ../src/drive.c ../src/drive.h ../src/disk_image.c ../src/disk_image.h ../src/virtual_drive.c ../src/virtual_drive.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL3_CFLAGS) -std=gnu11 -Wall -Wextra -I../src \
		test_prg_drive.c ../src/drive.c ../src/disk_image.c ../src/virtual_drive.c -o $@

test-vdrive-blocks: test_vdrive_blocks.c ../src/virtual_drive.c ../src/virtual_drive.h ../src/disk_image.c ../src/disk_image.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=gnu11 -Wall -Wextra -I../src \
		test_vdrive_blocks.c ../src/virtual_drive.c ../src/disk_image.c -o $@

test-overlay: test_overlay.c ../src/overlay.c ../src/overlay.h ../src/config.c ../src/cartridge.c ../src/mem.c ../src/mmu.c ../src/drive.c ../src/disk_image.c ../src/virtual_drive.c ../src/joyport.c ../src/drive_monitor.c ../src/drive_sound_samples.h ../src/tape.c ../src/tape.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL3_CFLAGS) -std=gnu11 -Wall -Wextra -I../src \
		test_overlay.c ../src/overlay.c ../src/config.c ../src/cartridge.c ../src/mem.c ../src/mmu.c ../src/drive.c \
		../src/disk_image.c ../src/virtual_drive.c ../src/joyport.c ../src/drive_monitor.c ../src/tape.c ../src/reu.c $(SDL3_LIBS) -lm -o $@

test-display-footer: test_display_footer.c ../src/display.c ../src/display.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL3_CFLAGS) -std=gnu11 -Wall -Wextra -I../src \
		test_display_footer.c ../src/display.c $(SDL3_LIBS) -o $@

test-leds: test_leds.c ../src/leds.c ../src/leds.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL3_CFLAGS) -std=gnu11 -Wall -Wextra -I../src \
		test_leds.c ../src/leds.c $(SDL3_LIBS) -o $@

test-vic: test_vic.c ../src/vic.c ../src/vic.h ../src/display.h ../src/mem.c ../src/mem.h ../src/mmu.c ../src/mmu.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL3_CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_vic.c ../src/vic.c ../src/mem.c ../src/mmu.c -o $@

test-vdc: test_vdc.c ../src/vdc.c ../src/vdc.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL3_CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_vdc.c ../src/vdc.c -o $@

test-snapshot: test_snapshot.c ../src/snapshot.c ../src/snapshot.h ../src/tape.c ../src/tape.h ../src/c128.h ../src/vdc.h ../src/reu.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL3_CFLAGS) -std=gnu11 -Wall -Wextra -I../src \
		test_snapshot.c ../src/snapshot.c ../src/tape.c ../src/reu.c -lm -o $@

test-picotron128: test_picotron128.c ../src/picotron128.c ../src/picotron128.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_picotron128.c ../src/picotron128.c -o $@

test-reu: test_reu.c ../src/reu.c ../src/reu.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_reu.c ../src/reu.c -o $@

check: $(TESTS)
	./test-reu
	./test-picotron128
	./test-cpu
	./test-machine-clock
	./test-real-drives
	./test-mmu
	./test-mem
	./test-cartridge
	./test-cia
	./test-sid
	./test-config
	./test-frame-pacer
	./test-drive-warp
	./test-joyport
	./test-c128-keyboard
	./test-mos6502dis
	./test-gifcap
	./test-videocap
	./test-d64
	./test-d64-save
	./test-disk-formats
	./test-drive
	./test-drive1571cr
	./test-drive1581
	./test-wd1770
	./test-wd1770-write
	./test-drive-monitor
	./test-tape
	./test-gcr-drive
	./test-gcr-write
	./test-via6522
	./test-iec-bus
	./test-prg-drive
	./test-vdrive-blocks
	./test-overlay
	./test-display-footer
	./test-leds
	./test-vic
	./test-vdc
	./test-snapshot

clean:
	rm -f $(TESTS)

test-drive1571cr: ../src/drive_cpu6502.h

test-drive1581: test_drive1581.c ../src/drive1581.c ../src/drive1581.h ../src/drive_cpu6502.c ../src/drive_cpu6502.h ../src/cia.c ../src/cia.h ../src/wd1770.c ../src/wd1770.h ../src/disk_image.c ../src/disk_image.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_drive1581.c ../src/drive1581.c ../src/drive_cpu6502.c ../src/cia.c ../src/wd1770.c ../src/disk_image.c -o $@

test-wd1770: test_wd1770.c ../src/wd1770.c ../src/wd1770.h ../src/disk_image.c ../src/disk_image.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_wd1770.c ../src/wd1770.c ../src/disk_image.c -o $@

test-wd1770-write: test_wd1770_write.c ../src/wd1770.c ../src/wd1770.h ../src/disk_image.c ../src/disk_image.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -I../src \
		test_wd1770_write.c ../src/wd1770.c ../src/disk_image.c -o $@

test-real-drives: test_real_drives.c $(MACHINE_SOURCES) ../src/paste.c $(wildcard ../src/*.h) ../src/vice/6510core.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SDL3_CFLAGS) -std=gnu11 -Wall -Wextra \
		-ffunction-sections -fdata-sections $(GC_SECTIONS_LDFLAGS) -I../src \
		test_real_drives.c $(MACHINE_SOURCES) ../src/paste.c $(SDL3_LIBS) -lm -o $@
