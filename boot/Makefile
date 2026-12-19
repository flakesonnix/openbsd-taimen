# NOTE: nixpkgs gcc-arm-embedded is AArch32-only; AArch64 needs
# aarch64-none-elf- (pkgsCross.aarch64-embedded) or aarch64-unknown-linux-gnu-.
CROSS ?= aarch64-none-elf-
CC=$(CROSS)gcc
OBJCOPY=$(CROSS)objcopy

SHIM_BASE ?= 0x40000000
UART ?= PL011
TEST_HARNESS ?=0

ifeq ($(UART),PL011)
UART_FLAGS := -DUART_PL011 -DUART_BASE=0x09000000
else ifeq ($(UART),UARTDM)
UART_FLAGS := -DUART_UARTDM -DUART_BASE=0xc1b0000
else
$(error UART must be PL011 or UARTDM, got '$(UART)')
endif

ifeq ($(TEST_HARNESS),1)
TEST_HARNESS_FLAGS := -DTEST_HARNESS -DTEST_DTB_ADDR=0x44000000
else
TEST_HARNESS_FLAGS :=
endif

CFLAGS = -ffreestanding -nostdlib -static -Wall -Wextra -O2 -march=armv8-a -mgeneral-regs-only $(UART_FLAGS) $(TEST_HARNESS_FLAGS)
LDFLAGS = -nostdlib -static -Wl,-T,shim.ld -Wl,--defsym,SHIM_BASE=$(SHIM_BASE) -Wl,--build-id=none

OBJS = entry.o shim_main.o uart.o

.PHONY: all clean

all: shim.elf shim.bin

shim.elf: $(OBJS) shim.ld
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJS)

shim.bin: shim.elf
	$(OBJCOPY) -O binary shim.elf shim.bin

entry.o: entry.S Makefile
	$(CC) $(CFLAGS) -c -o $@ entry.S

shim_main.o: shim_main.c uart.h Makefile
	$(CC) $(CFLAGS) -c -o $@ shim_main.c

uart.o: uart.c uart.h Makefile
	$(CC) $(CFLAGS) -c -o $@ uart.c

clean:
	rm -f shim.elf shim.bin $(OBJS)
