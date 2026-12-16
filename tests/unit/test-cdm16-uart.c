/*
 * CdM-16 UART device tests.
 */
#include "qemu/osdep.h"
#include "chardev/char-fe.h"
#include "chardev/char.h"
#include "hw/char/cdm_uart.h"
#include "hw/core/qdev-properties-system.h"
#include "hw/core/sysbus.h"
#include "io/channel-buffer.h"
#include "migration/vmstate.h"
#include "qapi/error.h"
#include "qemu/rcu.h"
#include "system/memory.h"
#include "system/reset.h"
#include "system/system.h"
#include "../../chardev/chardev-internal.h"
#include "../../migration/qemu-file.h"

/* Provide the main loop hook required by the system objects. */
int (*qemu_main)(void);

#define TYPE_TEST_UART_CHAR "cdm-uart-test-char"

typedef struct TestChar {
    Chardev parent;
    GByteArray *output;
    GSource *watch;
    int max_write_request;
    bool writable;
    bool supports_watch;
} TestChar;

typedef struct TestWatch {
    GSource parent;
    TestChar *chr;
    GIOCondition condition;
} TestWatch;

static gboolean dispatch_watch(GSource *source, GSourceFunc callback,
                               gpointer data)
{
    TestWatch *watch = (TestWatch *)source;
    FEWatchFunc notify = (FEWatchFunc)(void (*)(void))callback;

    return notify(NULL, watch->condition, data);
}

static void finalize_watch(GSource *source)
{
    TestWatch *watch = (TestWatch *)source;

    g_assert_true(watch->chr->watch == source);
    watch->chr->watch = NULL;
}

static GSourceFuncs watch_ops = {
    .dispatch = dispatch_watch,
    .finalize = finalize_watch,
};

static GSource *add_watch(Chardev *chr, GIOCondition condition)
{
    TestChar *backend = (TestChar *)chr;
    TestWatch *watch;

    g_assert_cmpint(condition, ==, G_IO_OUT | G_IO_HUP);
    if (!backend->supports_watch) {
        return NULL;
    }

    g_assert_null(backend->watch);
    backend->watch = g_source_new(&watch_ops, sizeof(*watch));
    watch = (TestWatch *)backend->watch;
    watch->chr = backend;
    return backend->watch;
}

static void signal_watch(TestChar *backend, GIOCondition condition)
{
    GSource *source = backend->watch;

    g_assert_nonnull(source);
    ((TestWatch *)source)->condition = condition;
    g_source_set_ready_time(source, 0);
    while (backend->watch == source) {
        g_main_context_iteration(NULL, false);
    }
}

static int write_char(Chardev *chr, const uint8_t *bytes, int len)
{
    TestChar *backend = (TestChar *)chr;

    if (!backend->writable) {
        errno = EAGAIN;
        return -1;
    }

    backend->max_write_request = MAX(backend->max_write_request, len);
    /* Force short writes when draining queued bytes. */
    g_byte_array_append(backend->output, bytes, 1);
    return 1;
}

static void test_char_class_init(ObjectClass *klass, const void *data)
{
    ChardevClass *cc = CHARDEV_CLASS(klass);

    cc->chr_write = write_char;
    cc->chr_add_watch = add_watch;
}

static const TypeInfo test_char_type = {
    .name = TYPE_TEST_UART_CHAR,
    .parent = TYPE_CHARDEV,
    .instance_size = sizeof(TestChar),
    .class_init = test_char_class_init,
};

static uint8_t read_reg(DeviceState *uart, int reg)
{
    MemoryRegion *mr = sysbus_mmio_get_region(SYS_BUS_DEVICE(uart), reg);
    uint64_t value;

    g_assert_cmpint(memory_region_dispatch_read(mr, 0, &value, MO_UB,
                                               MEMTXATTRS_UNSPECIFIED),
                    ==, MEMTX_OK);
    return value;
}

static void write_reg(DeviceState *uart, int reg, uint8_t value)
{
    MemoryRegion *mr = sysbus_mmio_get_region(SYS_BUS_DEVICE(uart), reg);

    g_assert_cmpint(memory_region_dispatch_write(mr, 0, value, MO_UB,
                                                MEMTXATTRS_UNSPECIFIED),
                    ==, MEMTX_OK);
}

static void transfer_state(DeviceState *source, DeviceState *destination)
{
    const VMStateDescription *vmsd = DEVICE_GET_CLASS(source)->vmsd;
    QIOChannelBuffer *buffer = qio_channel_buffer_new(0);
    QEMUFile *writer = qemu_file_new_output(QIO_CHANNEL(buffer));
    QEMUFile *reader;

    g_assert_true(vmstate_save_vmsd(writer, vmsd, source, NULL, &error_abort));
    /* Supply a byte for VMState's subsection lookahead. */
    qemu_put_byte(writer, 0);
    g_assert_cmpint(qemu_fflush(writer), ==, 0);
    buffer->offset = 0;
    reader = qemu_file_new_input(QIO_CHANNEL(buffer));
    g_assert_true(vmstate_load_vmsd(reader, vmsd, destination, vmsd->version_id,
                                  &error_abort));
    g_assert_cmphex(qemu_get_byte(reader), ==, 0);
    g_assert_cmpint(qemu_fclose(reader), ==, 0);
    g_assert_cmpint(qemu_fclose(writer), ==, 0);
    object_unref(OBJECT(buffer));
}

static void test_uart(void)
{
    enum { FLAGS, DATA };
    g_autoptr(GByteArray) output = g_byte_array_new();
    TestChar *backend = (TestChar *)object_new(TYPE_TEST_UART_CHAR);
    Chardev *chr = CHARDEV(backend);
    DeviceState *uart = qdev_new(TYPE_CDM_UART);
    DeviceState *offline = qdev_new(TYPE_CDM_UART);
    const uint8_t input[] = { 0, 0x80, 0xff };
    uint8_t burst[8193];

    backend->output = output;
    backend->supports_watch = true;
    chr->label = g_strdup("test-uart");
    object_property_add_child(get_chardevs_root(), chr->label, OBJECT(chr));
    /* Exercise cold-plugged devices after initializing the test machine. */
    uart->hotplugged = false;
    offline->hotplugged = false;
    qdev_prop_set_chr(uart, "chardev", chr);
    sysbus_realize(SYS_BUS_DEVICE(uart), &error_abort);
    sysbus_realize(SYS_BUS_DEVICE(offline), &error_abort);

    g_assert_cmphex(read_reg(uart, FLAGS), ==, 0);
    g_assert_cmphex(read_reg(uart, DATA), ==, 0);
    write_reg(uart, DATA, 'x');
    g_assert_cmpuint(output->len, ==, 0);

    qemu_chr_be_event(chr, CHR_EVENT_OPENED);
    g_assert_cmphex(read_reg(uart, FLAGS), ==, 1);
    g_assert_cmpint(qemu_chr_be_can_write(chr), ==, 4096);
    qemu_chr_be_write(chr, input, sizeof(input));
    g_assert_cmpint(qemu_chr_be_can_write(chr), ==, 4096 - sizeof(input));
    write_reg(uart, FLAGS, 0xff);
    g_assert_cmphex(read_reg(uart, FLAGS), ==, 3);

    /* A disconnected UART still exposes bytes already queued for the guest. */
    qemu_chr_be_event(chr, CHR_EVENT_CLOSED);
    for (size_t i = 0; i < sizeof(input); i++) {
        g_assert_cmphex(read_reg(uart, FLAGS), ==, 2);
        g_assert_cmphex(read_reg(uart, DATA), ==, input[i]);
    }
    g_assert_cmphex(read_reg(uart, FLAGS), ==, 0);
    qemu_chr_be_event(chr, CHR_EVENT_OPENED);

    write_reg(uart, DATA, 'A');
    write_reg(uart, DATA, 'B');
    qemu_chr_be_write(chr, input, sizeof(input));

    /* RX and queued TX survive the migration stream. */
    transfer_state(uart, uart);
    g_assert_nonnull(backend->watch);
    transfer_state(uart, offline);
    g_assert_cmphex(read_reg(offline, FLAGS), ==, 2);
    g_assert_cmphex(read_reg(offline, DATA), ==, input[0]);

    backend->writable = true;
    signal_watch(backend, G_IO_OUT);
    g_assert_cmpmem(output->data, output->len, "AB", 2);

    backend->writable = false;
    write_reg(uart, DATA, 'C');
    signal_watch(backend, G_IO_HUP);
    backend->supports_watch = false;
    write_reg(uart, DATA, 'D');
    g_assert_null(backend->watch);

    backend->supports_watch = true;
    write_reg(uart, DATA, 'E');
    qemu_chr_be_event(chr, CHR_EVENT_CLOSED);
    g_assert_null(backend->watch);
    qemu_chr_be_event(chr, CHR_EVENT_OPENED);

    write_reg(uart, DATA, 'F');
    qemu_devices_reset(RESET_TYPE_COLD);
    g_assert_null(backend->watch);
    g_assert_cmphex(read_reg(uart, FLAGS), ==, 1);
    write_reg(uart, DATA, 'G');
    g_assert_nonnull(backend->watch);
    backend->writable = true;
    transfer_state(uart, uart);
    g_assert_null(backend->watch);
    g_assert_cmpmem(output->data, output->len, "ABG", 3);

    g_byte_array_set_size(output, 0);
    backend->writable = false;
    for (size_t i = 0; i < sizeof(burst); i++) {
        burst[i] = i & 0xff;
        write_reg(uart, DATA, burst[i]);
    }
    backend->writable = true;
    signal_watch(backend, G_IO_OUT);
    g_assert_cmpint(backend->max_write_request, ==, 4096);
    g_assert_cmpmem(output->data, output->len, burst, sizeof(burst));

    qemu_chr_be_write(chr, burst, 4096);
    g_assert_cmpint(qemu_chr_be_can_write(chr), ==, 0);
    for (size_t i = 0; i < 4096; i++) {
        g_assert_cmphex(read_reg(uart, DATA), ==, burst[i]);
    }
    g_assert_cmpint(qemu_chr_be_can_write(chr), ==, 4096);

    qdev_unrealize(offline);
    object_unparent(OBJECT(offline));
    object_unref(OBJECT(offline));
    qdev_unrealize(uart);
    object_unparent(OBJECT(uart));
    object_unref(OBJECT(uart));
    drain_call_rcu();
    object_unparent(OBJECT(backend));
    object_unref(OBJECT(backend));
}

int main(int argc, char **argv)
{
    char machine[] = "-machine", none[] = "none", defaults[] = "-nodefaults";
    char display[] = "-display";
    char *qemu_argv[] = {
        argv[0], machine, none, defaults, display, none, NULL,
    };

    g_test_init(&argc, &argv, NULL);
    qemu_init(G_N_ELEMENTS(qemu_argv) - 1, qemu_argv);
    type_register_static(&test_char_type);
    g_test_add_func("/cdm16/uart/device", test_uart);
    return g_test_run();
}
