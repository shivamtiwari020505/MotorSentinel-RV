/* Execute the actual CLI against an emulated bring-up register bank. */
#define main msrv_bringup_main
#include "../tools/msrv_bringup.c"
#undef main
#include <errno.h>
#include <string.h>

static struct {
    uint32_t id, scratch, cycles, writes;
    int open_error, stuck_data, stuck_clock, duplicate_write, closed;
} fake;

int msrv_uio_open(msrv_uio *uio, const char *device)
{
    (void)uio;
    if (!device || strcmp(device, "/dev/uio7") != 0 || fake.open_error) {
        errno = EIO;
        return MSRV_ERR_IO;
    }
    return MSRV_OK;
}

void msrv_uio_close(msrv_uio *uio)
{
    (void)uio;
    fake.closed++;
}

static uint32_t fake_read(void *ctx, uint32_t offset)
{
    (void)ctx;
    switch (offset) {
    case 0: return fake.id;
    case 4: return fake.scratch;
    case 8:
        if (!fake.stuck_clock) fake.cycles += 100;
        return fake.cycles;
    case 12: return fake.writes;
    default: return 0;
    }
}

static void fake_write(void *ctx, uint32_t offset, uint32_t value)
{
    (void)ctx;
    if (offset == 4) {
        fake.scratch = fake.stuck_data ? (value & ~UINT32_C(1)) : value;
        fake.writes += fake.duplicate_write ? 2 : 1;
    }
}

void msrv_uio_io(msrv_uio *uio, msrv_io *io)
{
    (void)uio;
    *io = (msrv_io){fake_read, fake_write, NULL, NULL};
}

static void reset_fake(void)
{
    memset(&fake, 0, sizeof(fake));
    fake.id = UINT32_C(0x4d53b001);
    fake.scratch = UINT32_C(0xdeadbeef);
    fake.writes = UINT32_MAX - 10;  /* exercise counter wrap */
}

int main(void)
{
    char *argv[] = {"msrv_bringup", "/dev/uio7", NULL};
    int failures = 0;
    reset_fake();
    if (msrv_bringup_main(1, argv) != 2) failures++;
    if (msrv_bringup_main(2, argv) != 0 || fake.scratch != UINT32_C(0xdeadbeef) || fake.closed != 1)
        failures++;
    reset_fake();
    fake.id = MSRV_KERNEL_ID;  /* full motor core must not receive any writes */
    if (msrv_bringup_main(2, argv) != 1 || fake.writes != UINT32_MAX - 10 || fake.closed != 1)
        failures++;
    reset_fake();
    fake.open_error = 1;
    if (msrv_bringup_main(2, argv) != 1 || fake.closed != 0) failures++;
    reset_fake();
    fake.stuck_data = 1;
    if (msrv_bringup_main(2, argv) != 1 || fake.closed != 1) failures++;
    reset_fake();
    fake.stuck_clock = 1;
    if (msrv_bringup_main(2, argv) != 1 || fake.scratch != UINT32_C(0xdeadbeef)) failures++;
    reset_fake();
    fake.duplicate_write = 1;
    if (msrv_bringup_main(2, argv) != 1) failures++;
    printf("Bring-up CLI: 7 cases, %d failures\n", failures);
    return failures ? 1 : 0;
}
