#include "qemu/osdep.h"
#include "cpu.h"
#include "exec/cpu-common.h"
#include "hw/core/boards.h"
#include "hw/core/cpu.h"
#include "hw/core/hotplug.h"
#include "qapi/error.h"
#include "qemu/units.h"
#include "qemu/error-report.h"
#include "qom/object.h"
#include "system/address-spaces.h"
#include "system/reset.h"
#include "system/system.h"
#include "hw/char/cdm_uart.h"
#include "hw/core/sysbus.h"

#define TYPE_CDM16_MACHINE MACHINE_TYPE_NAME("cdm16")

OBJECT_DECLARE_SIMPLE_TYPE(CDM16MachineState, CDM16_MACHINE)

struct CDM16MachineState {
    MachineState parent_obj;

    CDM16CPU cpu;

    bool harvard;
    uint64_t uart_flags_addr;
    uint64_t uart_data_addr;

    MemoryRegion data_ram;
    MemoryRegion word_space;
    MemoryRegion word_ram;
    MemoryRegion word_uart[2];
};

static void cdm16_init_word_space(CDM16MachineState *s)
{
    Object *owner = OBJECT(s);
    hwaddr data_base = s->harvard ? 64 * KiB : 0;
    MemoryRegion *ram = s->harvard ? &s->data_ram : MACHINE(s)->ram;

    memory_region_init(&s->word_space, owner, "cdm16-word", data_base + 64 * KiB);
    memory_region_init_alias(&s->word_ram, owner, "cdm16-word-ram",
                             ram, 0, MIN(memory_region_size(ram), 64 * KiB));
    memory_region_add_subregion(&s->word_space, data_base, &s->word_ram);
    cpu_address_space_init(CPU(&s->cpu), CDM16_AS_WORD, "cdm16-word",
                           &s->word_space);
}

static void cdm16_map_uart_words(CDM16MachineState *s, hwaddr data_base)
{
    uint16_t registers[] = { s->uart_flags_addr, s->uart_data_addr };

    /*
     * The UART decodes the starting address. Mask aligned word accesses
     * that start at a register and keep words that start in RAM mapped
     * to the underlying RAM.
     */
    for (size_t i = 0; i < ARRAY_SIZE(registers); i++) {
        MemoryRegion *zero = &s->word_uart[i];
        g_autofree char *name = NULL;

        if (registers[i] & 1) {
            continue;
        }

        name = g_strdup_printf("cdm16-word-uart-%zu", i);
        memory_region_init_ram_flags_nomigrate(zero, OBJECT(s), name, 2, 0,
                                               &error_fatal);
        memory_region_set_readonly(zero, true);
        memory_region_add_subregion_overlap(&s->word_space,
                                            data_base + registers[i], zero, 1);
    }
}

static const HotplugHandler *
cdm16_get_hotplug_handler(MachineState *machine, DeviceState *dev)
{
    if (object_dynamic_cast(OBJECT(dev), TYPE_CDM_UART)) {
        return HOTPLUG_HANDLER(machine);
    }

    return NULL;
}

static void cdm16_uart_pre_plug(const HotplugHandler *handler, DeviceState *dev,
                                Error **errp)
{
    CDM16MachineState *s = CDM16_MACHINE(handler);

    if (s->cpu.uart_attached) {
        error_setg(errp, "CdM-16 supports only one UART device");
    }
}

static void cdm16_uart_plug(const HotplugHandler *handler, DeviceState *dev,
                            Error **errp)
{
    CDM16MachineState *s = CDM16_MACHINE(handler);
    SysBusDevice *uart = SYS_BUS_DEVICE(dev);
    hwaddr data_base = s->harvard ? 0x10000 : 0;

    cdm16_init_word_space(s);
    s->cpu.uart_attached = true;
    s->cpu.uart_flags_addr = s->uart_flags_addr;
    s->cpu.uart_data_addr = s->uart_data_addr;

    memory_region_transaction_begin();
    sysbus_mmio_map_overlap(uart, 0, data_base + s->uart_flags_addr, 1);
    sysbus_mmio_map_overlap(uart, 1, data_base + s->uart_data_addr, 1);
    cdm16_map_uart_words(s, data_base);
    memory_region_transaction_commit();
}

static bool cdm16_get_harvard(Object *obj, Error **errp)
{
    CDM16MachineState *s = CDM16_MACHINE(obj);

    return s->harvard;
}

static void cdm16_set_harvard(Object *obj, bool value, Error **errp)
{
    CDM16MachineState *s = CDM16_MACHINE(obj);

    s->harvard = value;
}

static void cdm16_machine_reset(MachineState *machine, ResetType type)
{
    CDM16MachineState *s = CDM16_MACHINE(machine);

    qemu_devices_reset(type);
    cpu_reset(CPU(&s->cpu));
}

static void cdm16_machine_init(MachineState *machine)
{
    CDM16MachineState *s = CDM16_MACHINE(machine);
    MemoryRegion *sysmem = get_system_memory();

    if (s->uart_flags_addr > UINT16_MAX ||
        s->uart_data_addr > UINT16_MAX ||
        s->uart_flags_addr == s->uart_data_addr) {
        error_report("UART flags and data addresses must be distinct "
                     "16-bit addresses");
        exit(EXIT_FAILURE);
    }

    /*
     * The RAM at address 0 is shared by code and data in von Neumann mode. In
     * Harvard mode, data RAM is mapped separately at 0x10000.
     */
    memory_region_add_subregion(sysmem, 0x0000, machine->ram);

    if (s->harvard) {
        memory_region_init_ram(&s->data_ram, NULL, "cdm16.data",
                               64 * KiB, &error_fatal);

        memory_region_add_subregion(sysmem, 0x10000, &s->data_ram);
    }

    object_initialize_child(OBJECT(machine), "cpu", &s->cpu, machine->cpu_type);

    s->cpu.harvard = s->harvard;

    qdev_realize(DEVICE(&s->cpu), NULL, &error_fatal);
}

static void cdm16_machine_instance_init(Object *obj) {
    CDM16MachineState *s = CDM16_MACHINE(obj);

    s->uart_flags_addr = 0xf000;
    s->uart_data_addr = 0xf001;
    object_property_add_uint64_ptr(obj, "uart-flags-addr", &s->uart_flags_addr,
                                   OBJ_PROP_FLAG_READWRITE);
    object_property_add_uint64_ptr(obj, "uart-data-addr", &s->uart_data_addr,
                                   OBJ_PROP_FLAG_READWRITE);
}

static void cdm16_machine_class_init(ObjectClass *klass, const void *data)
{
    MachineClass *mc = MACHINE_CLASS(klass);
    HotplugHandlerClass *hc = HOTPLUG_HANDLER_CLASS(klass);

    mc->desc = "CdM-16 minimal machine";

    mc->init = cdm16_machine_init;

    mc->default_cpu_type = TYPE_CDM16_CPU;

    mc->default_cpus = 1;
    mc->min_cpus = 1;
    mc->max_cpus = 1;

    mc->default_ram_size = 64 * KiB;
    mc->default_ram_id = "cdm16.ram";

    mc->reset = cdm16_machine_reset;
    mc->get_hotplug_handler = cdm16_get_hotplug_handler;
    hc->pre_plug = cdm16_uart_pre_plug;
    hc->plug = cdm16_uart_plug;
    machine_class_allow_dynamic_sysbus_dev(mc, TYPE_CDM_UART);

    object_class_property_add_bool(klass, "harvard", cdm16_get_harvard,
                                   cdm16_set_harvard);
}

static const TypeInfo cdm16_machine_type_info = {
    .name = TYPE_CDM16_MACHINE,
    .parent = TYPE_MACHINE,

    .instance_size = sizeof(CDM16MachineState),
    .instance_init = cdm16_machine_instance_init,

    .class_init = cdm16_machine_class_init,
    .interfaces = (const InterfaceInfo[]) {
        { TYPE_HOTPLUG_HANDLER },
        { }
    },
};

static void cdm16_machine_register_types(void)
{
    type_register_static(&cdm16_machine_type_info);
}

type_init(cdm16_machine_register_types)
