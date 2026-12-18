# STM32F446RE Cortex-M4 build.
#
# programs/  -> firmware you flash to the board (needs startup.s + linker.ld)
#               programs/<name>.c         single-file program
#               programs/<name>/main.c    multi-file program: every .c in that
#                                         folder plus every .c in lib/core and lib/devices
# lib/core/    -> peripheral drivers and helpers (uart, spi, clock, delay, ...)
# lib/devices/ -> drivers for off-board parts (rc522, mpu6500, ...)
#               both are shared by the multi-file programs; unused code is
#               dropped by --gc-sections
# lib/graphics/ -> framebuffer and font shared by oled and shooter
# Baton (the RTOS, ../baton-rtos) is compiled in when a program
# includes a baton header. Not with delay.h once Baton runs: it takes over SysTick.
# examples/  -> C sources compiled only to assembly for study (never flashed)

BUILD := build
PROGRAM ?= blink
NAME ?= regs

CC := arm-none-eabi-gcc
OBJCOPY := arm-none-eabi-objcopy
OBJDUMP := arm-none-eabi-objdump

CPUFLAGS := -mcpu=cortex-m4 -mthumb -mfloat-abi=soft
CMSIS_DIR := cmsis
BATON ?= ../baton-rtos
# Optimisation level for the board programs. Every build recompiles every file,
# so switching needs no clean: make flash PROGRAM=uart_dma OPT=0 (to debug)
OPT ?= 2
CFLAGS := $(CPUFLAGS) -ffreestanding -fno-builtin -ffunction-sections -fdata-sections \
           -Wall -Wextra -g -O$(OPT) -DSTM32F446xx -I$(CMSIS_DIR) -Ilib/core -Ilib/devices
ASMFLAGS := $(CPUFLAGS) -ffreestanding -fno-builtin -Wall -Wextra
OPTS := 0 1 2
LDFLAGS := $(CPUFLAGS) -T linker.ld -nostdlib -Wl,--gc-sections

# Discovered from the source trees, so adding a program needs no Makefile edit.
PROGRAMS := $(notdir $(basename $(wildcard programs/*.c))) \
            $(patsubst programs/%/main.c,%,$(wildcard programs/*/main.c))
EXAMPLES := $(notdir $(basename $(wildcard examples/*.c)))

.PHONY: all programs flash monitor viz-on viz-off clean examples example program $(PROGRAMS)

all: programs

programs: $(PROGRAMS)

# The OLED lab keeps its stick and play commands using the standalone game.
ifneq ($(filter oled shooter,$(P)),)
EXTRA_SRCS := $(wildcard lib/graphics/*.c)
CFLAGS += -Ilib/graphics
endif
ifeq ($(P),oled)
EXTRA_SRCS += $(filter-out programs/shooter/main.c,$(wildcard programs/shooter/*.c))
CFLAGS += -Iprograms/shooter
endif

# Build one board program: make program P=blink
program:
	@mkdir -p $(BUILD)/$(P)
	@if [ -f programs/$(P)/main.c ]; then srcs="$(wildcard programs/$(P)/*.c) $(wildcard lib/core/*.c) $(wildcard lib/devices/*.c) $(EXTRA_SRCS)"; \
	else srcs="programs/$(P).c"; fi; \
	incs=""; \
	if grep -qs '#include "baton' programs/$(P)/*.[ch] programs/$(P).c; then \
		[ -f $(BATON)/include/baton.h ] || { echo "$(P) needs Baton: not found in $(BATON)"; exit 1; }; \
		srcs="$$srcs $(wildcard $(BATON)/src/*.c $(BATON)/port/*.c)"; \
		incs="-I$(BATON)/include -I$(BATON)/src"; \
	fi; \
	objs=""; \
	for f in $$srcs; do \
		o=$(BUILD)/$(P)/$$(basename $$f .c).o; objs="$$objs $$o"; \
		printf '  CC      %s\n' "$$f"; \
		$(CC) $(CFLAGS) $$incs -c $$f -o $$o || exit 1; \
	done; \
	$(CC) $(CPUFLAGS) -c startup.s -o $(BUILD)/$(P)/startup.o && \
	$(CC) $(LDFLAGS) -Wl,-Map=$(BUILD)/$(P)/$(P).map \
		$$objs $(BUILD)/$(P)/startup.o \
		-o $(BUILD)/$(P)/$(P).elf
	@printf '  BIN     %s\n' "$(P).bin  (-O$(OPT))"
	@$(OBJCOPY) -O binary $(BUILD)/$(P)/$(P).elf $(BUILD)/$(P)/$(P).bin
	@printf '  LST     %s\n' "$(P).lst"
	@$(OBJDUMP) -d -S $(BUILD)/$(P)/$(P).elf > $(BUILD)/$(P)/$(P).lst

# Convenience target per program: make blink / make button / make systick
$(PROGRAMS): %: ; @$(MAKE) --no-print-directory program P=$*

# Flash a program to the board (defaults to blink)
flash:
	@$(MAKE) --no-print-directory program P=$(PROGRAM)
	@printf '  FLASH   %s\n' "$(PROGRAM)"
	@probe-rs download --chip STM32F446RE --protocol swd --connect-under-reset \
		--verify --reset --disable-progressbars \
		$(BUILD)/$(PROGRAM)/$(PROGRAM).elf

# Open the board's UART console (ST-LINK virtual COM port) at 115200 baud.
# Auto-detects /dev/tty.usbmodem*; override with: make monitor MONITOR_PORT=/dev/...
# Quit tio with Ctrl-t then q.
MONITOR_PORT ?= $(firstword $(wildcard /dev/tty.usbmodem*))
monitor:
	@test -n "$(MONITOR_PORT)" || { echo "no /dev/tty.usbmodem* found: is the Nucleo plugged in?"; exit 1; }
	@tio -b 115200 $(MONITOR_PORT); rc=$$?; stty sane 2>/dev/null; exit $$rc

# Lesson pages in the browser: make viz-on / make viz-off
# Local only (127.0.0.1). Override the port with VIZ_PORT=...
VIZ_PORT ?= 8765
VIZ_ARGS := $(VIZ_PORT) --bind 127.0.0.1 --directory visualizations
viz-on:
	@if lsof -nP -iTCP:$(VIZ_PORT) -sTCP:LISTEN >/dev/null; then \
		echo "port $(VIZ_PORT) is already in use (viz already on?): http://localhost:$(VIZ_PORT)/"; \
	else \
		nohup python3 -m http.server $(VIZ_ARGS) >/dev/null 2>&1 & \
		echo "viz on: http://localhost:$(VIZ_PORT)/"; \
	fi

# The [h] keeps the pattern from matching this recipe's own shell.
viz-off:
	@pkill -f "[h]ttp.server $(VIZ_ARGS)" \
		&& echo "viz off" || echo "viz was not running"

# Generate assembly for one example at every -O level: make example NAME=regs
example: example-$(NAME)

example-%:
	@mkdir -p $(BUILD)/examples/$*
	@for opt in $(OPTS); do \
		$(CC) $(ASMFLAGS) -O$$opt -S examples/$*.c \
			-o $(BUILD)/examples/$*/$*-O$$opt.s; \
	done

examples: $(addprefix example-,$(EXAMPLES))

clean:
	rm -rf $(BUILD)
