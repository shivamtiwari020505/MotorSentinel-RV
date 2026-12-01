/* Deliberately requires an explicit device and checks the bring-up ABI before
 * writes. Never use the motor control API with the bring-up peripheral. */
#define _POSIX_C_SOURCE 200809L
#include "motorsentinel_uio.h"
#include <stdio.h>
#include <time.h>

int main(int argc, char **argv)
{
    msrv_uio uio;
    msrv_io io;
    uint32_t saved, start_count, start_cycles, end_cycles;
    const struct timespec pause = {0, 1000000};
    unsigned int bit, invert;
    int failed = 0;

    if (argc != 2) {
        fprintf(stderr, "usage: msrv_bringup /dev/uioN\n");
        return 2;
    }
    if (msrv_uio_open(&uio, argv[1]) != MSRV_OK) {
        perror("open UIO");
        return 1;
    }
    msrv_uio_io(&uio, &io);
    if (io.read(io.ctx, 0) != UINT32_C(0x4d53b001)) {
        fprintf(stderr, "wrong peripheral ID; expected bring-up ABI 0x4d53b001\n");
        msrv_uio_close(&uio);
        return 1;
    }
    saved = io.read(io.ctx, 4);
    start_count = io.read(io.ctx, 12);
    for (bit = 0; bit < 32; bit++) {
        for (invert = 0; invert < 2; invert++) {
            uint32_t value = UINT32_C(1) << bit;
            if (invert) value = ~value;
            io.write(io.ctx, 4, value);
            if (io.read(io.ctx, 4) != value) failed = 1;
        }
    }
    io.write(io.ctx, 4, saved);
    if (io.read(io.ctx, 4) != saved ||
        io.read(io.ctx, 12) - start_count != 65u) failed = 1;
    start_cycles = io.read(io.ctx, 8);
    nanosleep(&pause, NULL);
    end_cycles = io.read(io.ctx, 8);
    if (end_cycles == start_cycles) failed = 1;
    printf("%s: ID, 64 walking-bit patterns, scratch restore, write count, running clock\n",
           failed ? "FAIL" : "PASS");
    printf("Observed PCLK increments: %u (not a calibrated frequency measurement)\n",
           end_cycles - start_cycles);
    msrv_uio_close(&uio);
    return failed ? 1 : 0;
}
