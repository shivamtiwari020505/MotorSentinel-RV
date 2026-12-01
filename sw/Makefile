# libmotorsentinel, msrvctl, the CPU baseline and the portable host tests.
#
#   make -C sw                                     Linux build (library, msrvctl, msrv_bench)
#   make -C sw CROSS_COMPILE=riscv64-linux-gnu-    PolarFire SoC (RISC-V Linux)
#   make -C sw test                                portable host tests, any OS
#   make -C sw dtbo PLIC_IRQ=<n>                   device-tree overlay
#
# Outputs go to build/sw/<target> at the repository root.

CROSS_COMPILE ?=
CC := $(CROSS_COMPILE)gcc
AR := $(CROSS_COMPILE)ar
DTC ?= dtc
CPP ?= cpp
TARGET := $(if $(CROSS_COMPILE),$(patsubst %-,%,$(CROSS_COMPILE)),native)
BUILD ?= ../build/sw/$(TARGET)
CFLAGS ?= -O2
CFLAGS += -std=c11 -Wall -Wextra -Wpedantic -Werror -Iinclude
LDFLAGS ?=
RUNNER ?=

HEADERS := include/motorsentinel.h include/motorsentinel_regs.h \
	include/motorsentinel_uio.h include/motorsentinel_baseline.h

.PHONY: all test uio-test bringup-test dtbo bringup-dtbo clean

all: $(BUILD)/libmotorsentinel.a $(BUILD)/msrvctl $(BUILD)/msrv_bench $(BUILD)/msrv_bringup

# Portable: none of the tests needs the Linux UIO backend.
test: $(BUILD)/test_motorsentinel $(BUILD)/test_baseline

# Linux-only: emulate sysfs and UIO system calls at the linker boundary.
# RUNNER=qemu-riscv64 and LDFLAGS=-static also exercise the RISC-V binary.
uio-test: $(BUILD)/test_uio
	$(RUNNER) $(BUILD)/test_uio

bringup-test: $(BUILD)/test_bringup
	$(RUNNER) $(BUILD)/test_bringup

$(BUILD)/test_bringup: tests/test_bringup.c tools/msrv_bringup.c $(HEADERS)
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/test_bringup.c

$(BUILD)/test_uio: tests/test_uio.c lib/motorsentinel_uio.c $(HEADERS)
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/test_uio.c lib/motorsentinel_uio.c \
		-Wl,--wrap=fopen,--wrap=open,--wrap=close,--wrap=sysconf,--wrap=mmap,--wrap=munmap

$(BUILD)/%.o: lib/%.c $(HEADERS)
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/libmotorsentinel.a: $(BUILD)/motorsentinel.o $(BUILD)/motorsentinel_uio.o \
		$(BUILD)/motorsentinel_baseline.o
	$(AR) rcs $@ $^

$(BUILD)/msrvctl: tools/msrvctl.c $(BUILD)/libmotorsentinel.a
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $< $(BUILD)/libmotorsentinel.a

$(BUILD)/msrv_bringup: tools/msrv_bringup.c $(BUILD)/libmotorsentinel.a
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $< $(BUILD)/libmotorsentinel.a

bringup-dtbo:
	mkdir -p $(BUILD)
	$(DTC) -@ -I dts -O dtb -o $(BUILD)/motorsentinel-bringup.dtbo linux/motorsentinel-bringup.dtso

$(BUILD)/msrv_bench: tools/msrv_bench.c lib/motorsentinel.c lib/motorsentinel_baseline.c $(HEADERS)
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tools/msrv_bench.c lib/motorsentinel.c \
		lib/motorsentinel_baseline.c

$(BUILD)/test_motorsentinel: tests/test_motorsentinel.c lib/motorsentinel.c $(HEADERS)
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/test_motorsentinel.c lib/motorsentinel.c

$(BUILD)/test_baseline: tests/test_baseline.c lib/motorsentinel_baseline.c $(HEADERS)
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/test_baseline.c lib/motorsentinel_baseline.c

# The PLIC source of the fabric interrupt comes from the integrated design's
# memory map and is deliberately required rather than guessed.
dtbo:
	@test -n "$(PLIC_IRQ)" || { echo "set PLIC_IRQ to the PLIC source of the MSS_INT_F2M line used for irq_o"; exit 1; }
	mkdir -p $(BUILD)
	$(CPP) -nostdinc -undef -x assembler-with-cpp -DMSRV_PLIC_IRQ=$(PLIC_IRQ) \
		linux/motorsentinel-overlay.dtso -o $(BUILD)/motorsentinel-overlay.pp.dtso
	$(DTC) -@ -I dts -O dtb -o $(BUILD)/motorsentinel-overlay.dtbo \
		$(BUILD)/motorsentinel-overlay.pp.dtso

clean:
	rm -rf $(BUILD)
