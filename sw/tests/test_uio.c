/* Linux UIO mapping tests. Linker wrappers emulate the kernel/sysfs boundary
 * without requiring a board, root, or changes to /sys or /dev. */
#define _POSIX_C_SOURCE 200809L

#include "motorsentinel_uio.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static int checks;
static int failures;

#define CHECK(condition, message)                                      \
    do {                                                               \
        checks++;                                                      \
        if (!(condition)) {                                            \
            failures++;                                                \
            printf("FAIL: %s (line %d)\n", message, __LINE__);           \
        }                                                              \
    } while (0)

static struct {
    const char *size;
    const char *offset;
    long page;
    size_t kernel_size;
    size_t mapped;
    size_t unmapped;
    int opens;
    int closes;
    int maps;
    int unmaps;
    int open_error;
    int map_error;
    uint32_t memory[65536 / sizeof(uint32_t)];
} fake;

static void reset_fake(void)
{
    memset(&fake, 0, sizeof(fake));
    fake.size = "0x1000\n";
    fake.offset = "0x600\n";
    fake.page = 4096;
    fake.kernel_size = 4096;
}

FILE *__wrap_fopen(const char *path, const char *mode)
{
    const char *value = NULL;
    FILE *file;

    CHECK(strcmp(mode, "r") == 0, "sysfs is opened read-only");
    if (strcmp(path, "/sys/class/uio/uio7/maps/map0/size") == 0)
        value = fake.size;
    else if (strcmp(path, "/sys/class/uio/uio7/maps/map0/offset") == 0)
        value = fake.offset;
    else if (strcmp(path, "/sys/class/uio/uio7/name") == 0)
        value = "motorsentinel\n";
    if (!value) {
        errno = ENOENT;
        return NULL;
    }
    file = tmpfile();
    if (!file) {
        perror("tmpfile");
        exit(EXIT_FAILURE);
    }
    fputs(value, file);
    rewind(file);
    return file;
}

int __wrap_open(const char *path, int flags, ...)
{
    fake.opens++;
    CHECK(strcmp(path, "/dev/uio7") == 0, "correct UIO device opened");
    CHECK(flags == (O_RDWR | O_CLOEXEC), "UIO descriptor flags");
    if (fake.open_error) {
        errno = fake.open_error;
        return -1;
    }
    return 123;
}

int __wrap_close(int fd)
{
    CHECK(fd == 123, "correct descriptor closed");
    fake.closes++;
    /* Successful cleanup must not overwrite the original mmap errno. */
    errno = EINTR;
    return 0;
}

long __wrap_sysconf(int name)
{
    CHECK(name == _SC_PAGESIZE, "query system page size");
    return fake.page;
}

void *__wrap_mmap(void *addr, size_t length, int prot, int flags, int fd,
                  off_t offset)
{
    fake.maps++;
    fake.mapped = length;
    CHECK(addr == NULL && fd == 123, "map the UIO descriptor");
    CHECK(prot == (PROT_READ | PROT_WRITE) && flags == MAP_SHARED,
          "shared read/write mapping");
    CHECK(offset == 0, "select UIO map0 at file offset zero");
    /* uio_pdrv_genirq publishes an already page-rounded size. uio_mmap
     * rejects a request larger than that region. */
    if (fake.map_error || length > fake.kernel_size || length == 0) {
        errno = fake.map_error ? fake.map_error : EINVAL;
        return MAP_FAILED;
    }
    return fake.memory;
}

int __wrap_munmap(void *addr, size_t length)
{
    CHECK(addr == fake.memory, "unmap the original base pointer");
    fake.unmaps++;
    fake.unmapped = length;
    return 0;
}

static void check_closed(const msrv_uio *uio)
{
    CHECK(uio->fd == -1 && uio->map == NULL && uio->regs == NULL &&
          uio->map_length == 0, "closed state has no mapping or descriptor");
}

static void valid_mapping(const char *size, const char *offset, long page,
                          size_t expected_size, size_t expected_offset,
                          int discover)
{
    msrv_uio uio;
    msrv_io io;
    int result;

    reset_fake();
    fake.size = size;
    fake.offset = offset;
    fake.page = page;
    fake.kernel_size = expected_size;
    result = msrv_uio_open(&uio, discover ? NULL : "/dev/uio7");
    CHECK(result == MSRV_OK, "valid UIO region opens successfully");
    if (result != MSRV_OK) {
        msrv_uio_close(&uio);
        return;
    }
    CHECK(fake.mapped == expected_size && uio.map_length == expected_size,
          "map sysfs size without adding the device offset");
    CHECK((volatile uint8_t *)uio.regs ==
          (volatile uint8_t *)fake.memory + expected_offset,
          "add sysfs offset only to the register pointer");
    msrv_uio_io(&uio, &io);
    fake.memory[expected_offset / 4] = MSRV_KERNEL_ID;
    CHECK(io.read(io.ctx, MSRV_REG_ID_VERSION) == MSRV_KERNEL_ID,
          "read registers relative to the device offset");
    io.write(io.ctx, MSRV_REG_ACQ_SAMPLES, 42);
    CHECK(fake.memory[(expected_offset + MSRV_REG_ACQ_SAMPLES) / 4] == 42,
          "access the final acquisition register inside the region");
    msrv_uio_close(&uio);
    CHECK(fake.closes == 1 && fake.unmaps == 1 &&
          fake.unmapped == expected_size, "close releases exact mapping once");
    check_closed(&uio);
    msrv_uio_close(&uio);
    CHECK(fake.closes == 1 && fake.unmaps == 1, "close is idempotent");
}

static void invalid_mapping(const char *size, const char *offset, long page)
{
    msrv_uio uio;
    int result;

    reset_fake();
    fake.size = size;
    fake.offset = offset;
    fake.page = page;
    result = msrv_uio_open(&uio, "/dev/uio7");
    CHECK(result == MSRV_ERR_IO, "invalid map metadata is rejected");
    CHECK(errno != 0, "metadata failure reports errno");
    CHECK(fake.opens == 0 && fake.maps == 0,
          "reject bad metadata before opening or mapping hardware");
    if (result == MSRV_OK)
        msrv_uio_close(&uio);
    check_closed(&uio);
}

int main(void)
{
    msrv_uio uio;

    /* Provisional 0x40000600/0x100 APB resource on a 4 KiB kernel. */
    valid_mapping("0x1000\n", "0x600\n", 4096, 4096, 0x600, 0);
    valid_mapping("0x1000\n", "0\n", 4096, 4096, 0, 1);
    /* Resource near a page end, and a kernel with larger pages. */
    valid_mapping("0x2000\n", "0xf80\n", 4096, 8192, 0xf80, 0);
    valid_mapping("0x10000\n", "0x600\n", 65536, 65536, 0x600, 0);

    invalid_mapping(NULL, "0x600\n", 4096);
    invalid_mapping("0x1000\n", NULL, 4096);
    invalid_mapping("", "0\n", 4096);
    invalid_mapping("garbage\n", "0\n", 4096);
    invalid_mapping("0x1000junk\n", "0\n", 4096);
    invalid_mapping("-4096\n", "0\n", 4096);
    invalid_mapping("184467440737095516160\n", "0\n", 4096);
    invalid_mapping("0\n", "0\n", 4096);
    invalid_mapping("0x1001\n", "0\n", 4096);
    invalid_mapping("0x1000\n", "garbage\n", 4096);
    invalid_mapping("0x1000\n", "0x600junk\n", 4096);
    invalid_mapping("0x1000\n", "-4\n", 4096);
    invalid_mapping("0x1000\n", "0x601\n", 4096);
    invalid_mapping("0x1000\n", "0x1000\n", 4096);
    invalid_mapping("0x1000\n", "0xf80\n", 4096);
    invalid_mapping("0x1000\n", "0\n", -1);

    reset_fake();
    fake.open_error = EACCES;
    CHECK(msrv_uio_open(&uio, "/dev/uio7") == MSRV_ERR_IO && errno == EACCES,
          "report device-open error");
    CHECK(fake.maps == 0 && fake.closes == 0, "failed open owns no resources");
    check_closed(&uio);

    reset_fake();
    fake.map_error = ENOMEM;
    CHECK(msrv_uio_open(&uio, "/dev/uio7") == MSRV_ERR_IO && errno == ENOMEM,
          "preserve mmap errno across descriptor cleanup");
    CHECK(fake.closes == 1 && fake.unmaps == 0,
          "failed mmap closes descriptor without unmapping");
    check_closed(&uio);
    msrv_uio_close(&uio);
    CHECK(fake.closes == 1, "close after failed mmap is safe");

    printf("UIO mapping: %d checks, %d failures\n", checks, failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
