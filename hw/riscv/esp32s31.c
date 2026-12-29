/*
 * ESP32-S31 SoC and machine
 *
 * Both HP cores, CLIC intmatrix, boot-critical peripherals, crypto
 * accelerators, and Synopsys DesignWare EMAC at DR_REG_GMAC_BASE (with
 * OpenCores Ethernet selectable via `-nic ...,model=open_eth`). The LP core is
 * not modelled.
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#include "qemu/osdep.h"
#include "qemu/log.h"
#include "qemu/error-report.h"
#include "hw/qdev-properties.h"
#include "qemu/units.h"
#include "qemu/timer.h"
#include "qemu/datadir.h"
#include "qapi/error.h"
#include "hw/hw.h"
#include "hw/boards.h"
#include "hw/irq.h"
#include "hw/loader.h"
#include "hw/riscv/riscv_hart.h"
#include "target/riscv/esp_cpu.h"
#include "hw/riscv/boot.h"
#include "sysemu/sysemu.h"
#include "sysemu/tcg.h"
#include "sysemu/runstate.h"
#include "sysemu/reset.h"
#include "sysemu/blockdev.h"
#include "sysemu/block-backend.h"
#include "elf.h"
#include "exec/address-spaces.h"
#include "hw/misc/esp32s31_reg.h"
#include "hw/misc/esp32s31_cache.h"
#include "hw/misc/esp32s31_spi_mem.h"
#include "hw/misc/esp32s31_psram_mem.h"
#include "hw/misc/esp32s31_hp_sys_clkrst.h"
#include "hw/misc/esp32s31_hp_system.h"
#include "hw/misc/esp32s31_lp.h"
#include "hw/misc/esp_usj.h"
#include "hw/misc/esp32s31_cnnt.h"
#include "hw/net/esp_emac.h"
#include "hw/sd/dwc_sdmmc.h"
#include "hw/misc/esp32c6_modem.h"
#include "hw/misc/esp32c5_i2c_ana_mst.h"
#include "hw/misc/esp32p4_sha.h"
#include "hw/dma/esp32p4_axi_gdma.h"
#include "hw/misc/esp32c6_aes.h"
#include "hw/misc/esp32c6_rsa.h"
#include "hw/misc/esp_ecc.h"
#include "hw/misc/esp_ecdsa.h"
#include "hw/nvram/esp32s31_efuse.h"
#include "hw/misc/unimp.h"
#include "hw/char/esp32p4_uart.h"
#include "hw/gpio/esp32s31_gpio.h"
#include "hw/riscv/esp32s31_intmatrix.h"
#include "hw/timer/esp32p4_timg.h"
#include "hw/timer/esp32p4_systimer.h"
#include "hw/timer/esp_timg.h"
#include "hw/timer/esp_systimer.h"
#include "hw/ssi/esp32p4_spi.h"
#include "hw/ssi/esp_gpspi.h"
#include "hw/ssi/ssi.h"
#include "net/net.h"

#define ESP32S31_RESET_ADDRESS       0x2F800000
#define ESP32S31_CORE1_RESET_HOLD_NS (100 * SCALE_US)
#define ESP32S31_RESET_GPIO_NAME     "esp32s31.machine.reset_gpio"

#define ESP32S31_IROM_SIZE           (320 * 1024)
#define ESP32S31_IRAM_SIZE           (512 * 1024)
#define ESP32S31_LP_RAM_SIZE         (32 * 1024)

#define ESP32S31_FLASH_NONCACHE_BASE 0xA0000000
#define ESP32S31_PSRAM_NONCACHE_BASE 0xC0000000

struct Esp32S31MachineState {
    MachineState parent;

    unsigned num_cpus;
    EspRISCVCPU cpu[ESP32S31_CPU_COUNT];
    /*
     * Per-hart address spaces so each core reaches its own CLIC at
     * DR_REG_CLIC_BASE and the other core's at DR_REG_CLIC_CORE1_BASE.
     */
    MemoryRegion cpu_mem[ESP32S31_CPU_COUNT];
    BusState periph_bus;

    /* core1 runs only once clocked, out of reset, and not stalled */
    bool core1_clk_run;
    bool core1_stalled;
    bool core1_reset_pending;
    QEMUTimer core1_reset_hold;
    bool core1_idle;

    ESP32S31IntMatrixState intmatrix[ESP32S31_CPU_COUNT];
    ESP32P4UARTState uart[ESP32S31_UART_COUNT];
    ESPUsjState jtag;
    ESP32S31GPIOState gpio;
    ESP32P4TimgState timg[2];
    ESP32P4SysTimerState systimer;
    ESP32S31CacheState cache;
    ESP32S31SpiMemState spi_mem;
    ESP32S31PsramMemState psram_mem;
    ESP32P4SpiState spi1;
    ESPGpspiState spi2;
    ESPGpspiState spi3;
    ESP32S31HpSysClkrstState hp_sys_clkrst;
    ESP32S31HpSystemState hp_system;
    ESP32S31LpState lp;
    ESP32S31CnntState cnnt;
    ESPEmacState emac;
    DWCSDMMCState sdmmc;
    ESP32C6ModemState modem_lpcon;
    ESP32C5I2cAnaMstState i2c_ana_mst;
    ESP32P4AxiGdmaState axi_gdma;
    ESP32P4ShaState sha;
    ESP32C6AesState aes;
    ESP32C6RsaState rsa;
    ESPEccState ecc;
    ESPEcdsaState ecdsa;
    ESP32S31EfuseState efuse;
};

#define TYPE_ESP32S31_MACHINE MACHINE_TYPE_NAME("esp32s31")
OBJECT_DECLARE_SIMPLE_TYPE(Esp32S31MachineState, ESP32S31_MACHINE)

enum MemoryRegions {
    ESP32S31_MEMREGION_IROM,
    ESP32S31_MEMREGION_IRAM,
    ESP32S31_MEMREGION_LPRAM,
};

static const struct MemmapEntry {
    hwaddr base;
    hwaddr size;
} esp32s31_memmap[] = {
    /* HP mask ROM — reset vector */
    [ESP32S31_MEMREGION_IROM]  = { 0x2F800000, ESP32S31_IROM_SIZE },
    /* Internal HP SRAM (IRAM/DRAM shared) */
    [ESP32S31_MEMREGION_IRAM]  = { 0x2F000000, ESP32S31_IRAM_SIZE },
    /* LP SRAM */
    [ESP32S31_MEMREGION_LPRAM] = { 0x2E000000, ESP32S31_LP_RAM_SIZE },
};

static void esp32s31_reset_request(void *opaque, int n, int level)
{
    if (level) {
        qemu_system_reset_request(SHUTDOWN_CAUSE_GUEST_RESET);
    }
}

/* CPU clock: HP root clock source selected in HP_SYS_CLKRST, divided in CPU_FREQ_CTRL0 */
static void esp32s31_cpu_clk_changed(void *opaque)
{
    Esp32S31MachineState *ms = ESP32S31_MACHINE(opaque);
    uint32_t root_hz = ESP32S31_XTAL_FREQ_HZ;

    switch (esp32s31_hp_sys_clkrst_soc_clk_sel(&ms->hp_sys_clkrst)) {
    case 1:
        root_hz = esp32s31_lp_cpll_freq_hz(&ms->lp, ESP32S31_XTAL_FREQ_HZ);
        break;
    case 2:
        root_hz = ESP_RC_FAST_FREQ;
        break;
    case 3:
        root_hz = 240000000;
        break;
    default:
        break;
    }
    if (root_hz == 0) {
        return;
    }

    const uint32_t freq_hz =
        root_hz / esp32s31_hp_sys_clkrst_cpu_div(&ms->hp_sys_clkrst);

    for (unsigned i = 0; i < ms->num_cpus; i++) {
        esp_cpu_set_freq(&ms->cpu[i], freq_hz);
    }
}

static void esp32s31_crypto_reset_request(void *opaque, int n, int level)
{
    if (!level) {
        return;
    }
    device_cold_reset(DEVICE(opaque));
}

/* TIMG0 frequency calibration mux lives in HP_SYS_CLKRST.TIMERGRP0_TGRT_CTRL0 */
static void esp32s31_tgrt_cali_changed(void *opaque, uint32_t cali_src,
                                       uint32_t div)
{
    Esp32S31MachineState *ms = ESP32S31_MACHINE(opaque);
    uint32_t src_hz = 0;

    switch (cali_src) {
    case 0: /* MPLL */
        src_hz = 500000000;
        break;
    case 1: /* BBPLL */
        src_hz = 480000000;
        break;
    case 2: /* CPLL */
        src_hz = esp32s31_lp_cpll_freq_hz(&ms->lp, ESP32S31_XTAL_FREQ_HZ);
        break;
    case 3: /* APLL */
        src_hz = 105000000;
        break;
    case 4: /* AHB */
    case 6: /* ROM */
        src_hz = 100000000;
        break;
    case 5: /* APB */
        src_hz = 40000000;
        break;
    case 7: /* RC_FAST */
        src_hz = ESP_RC_FAST_FREQ;
        break;
    case 8: /* RC_SLOW */
        src_hz = 136000;
        break;
    case 10: /* 32K_XTAL */
        src_hz = 32768;
        break;
    case 12: /* XTAL */
        src_hz = ESP32S31_XTAL_FREQ_HZ;
        break;
    case 14: /* CORE0 */
    case 15: /* CORE1 */
        src_hz = 320000000;
        break;
    default:
        src_hz = 136000;
        break;
    }

    if (div == 0) {
        div = 1;
    }
    const uint32_t freq = MAX(1U, src_hz / div);
    ESPTimgState *timg0 = ESP_TIMG(&ms->timg[0]);
    for (size_t i = 0; i < ARRAY_SIZE(timg0->cali_osc_freq); i++) {
        timg0->cali_osc_freq[i] = freq;
    }
}

/* Apply the requested core1 state. Runs on core1's thread. */
static void esp32s31_core1_apply(CPUState *cs, run_on_cpu_data data)
{
    Esp32S31MachineState *ms = data.host_ptr;
    EspRISCVCPU *cpu = ESP_CPU(cs);
    const bool run = ms->core1_clk_run && !ms->core1_stalled &&
                     !timer_pending(&ms->core1_reset_hold);

    if (!cpu->stalled) {
        ms->core1_idle = cs->halted;
    }

    if (ms->core1_reset_pending) {
        ms->core1_reset_pending = false;
        ms->core1_idle = false;
        cpu_reset(cs);
    }

    cpu->stalled = !run;
    cs->halted = run ? ms->core1_idle : 1;
}

static void esp32s31_core1_refresh(Esp32S31MachineState *ms)
{
    if (ms->num_cpus < 2) {
        return;
    }

    async_run_on_cpu(CPU(&ms->cpu[1]), esp32s31_core1_apply,
                     RUN_ON_CPU_HOST_PTR(ms));
}

static void esp32s31_core1_reset_hold_done(void *opaque)
{
    esp32s31_core1_refresh(opaque);
}

static void esp32s31_core1_run_request(void *opaque, int n, int level)
{
    Esp32S31MachineState *ms = ESP32S31_MACHINE(opaque);
    ms->core1_clk_run = level;
    if (!level) {
        ms->core1_reset_pending = true;
    }
    esp32s31_core1_refresh(ms);
}

static void esp32s31_core1_stall_request(void *opaque, int n, int level)
{
    Esp32S31MachineState *ms = ESP32S31_MACHINE(opaque);
    ms->core1_stalled = level;
    if (level) {
        ms->hp_system.core_stalled_mask |= BIT(1);
    } else {
        ms->hp_system.core_stalled_mask &= ~BIT(1);
    }
    esp32s31_core1_refresh(ms);
}

static void esp32s31_core1_sw_reset_request(void *opaque, int n, int level)
{
    Esp32S31MachineState *ms = ESP32S31_MACHINE(opaque);

    if (level) {
        timer_mod(&ms->core1_reset_hold, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) +
                                         ESP32S31_CORE1_RESET_HOLD_NS);
        ms->core1_reset_pending = true;
        esp32s31_core1_refresh(ms);
    }
}

typedef struct Esp32S31IrqFanout {
    qemu_irq out[ESP32S31_CPU_COUNT];
    unsigned count;
} Esp32S31IrqFanout;

static void esp32s31_irq_fanout(void *opaque, int n, int level)
{
    Esp32S31IrqFanout *f = opaque;

    for (unsigned i = 0; i < f->count; i++) {
        qemu_set_irq(f->out[i], level);
    }
}

static qemu_irq esp32s31_intmatrix_in(Esp32S31MachineState *ms, int source)
{
    if (ms->num_cpus < 2) {
        return qdev_get_gpio_in(DEVICE(&ms->intmatrix[0]), source);
    }

    Esp32S31IrqFanout *f = g_new0(Esp32S31IrqFanout, 1);
    f->count = ms->num_cpus;
    for (unsigned i = 0; i < ms->num_cpus; i++) {
        f->out[i] = qdev_get_gpio_in(DEVICE(&ms->intmatrix[i]), source);
    }
    return qemu_allocate_irq(esp32s31_irq_fanout, f, 0);
}

static void esp32s31_init_spi_flash(Esp32S31MachineState *ms, BlockBackend *blk)
{
    DeviceState *spi_master = DEVICE(&ms->spi1);
    BusState *spi_bus = qdev_get_child_bus(spi_master, "spi");
    const char *flash_model = NULL;

    switch (blk_getlength(blk)) {
    case 2 * MiB:
        flash_model = "w25x16";
        break;
    case 4 * MiB:
        flash_model = "gd25q32";
        break;
    case 8 * MiB:
        flash_model = "gd25q64";
        break;
    case 16 * MiB:
        flash_model = "gd25q128";
        break;
    default:
        error_report("Failed to initialize SPI flash: unsupported size");
        return;
    }

    DeviceState *flash_dev = qdev_new(flash_model);
    qdev_prop_set_drive(flash_dev, "drive", blk);
    qdev_prop_set_uint8(flash_dev, "cs", 1);
    qdev_realize(flash_dev, spi_bus, &error_fatal);
    qdev_connect_gpio_out_named(spi_master, SSI_GPIO_CS, 0,
                                qdev_get_gpio_in_named(flash_dev,
                                                       SSI_GPIO_CS, 0));
}

static void esp32s31_emac_phy_intf_changed(void *opaque, uint8_t phy_intf_sel)
{
    esp_emac_set_phy_intf(ESP_EMAC(opaque), phy_intf_sel);
}

static void esp32s31_emac_ptp_clk_changed(void *opaque, uint32_t clk_hz)
{
    esp_emac_set_ptp_clk_hz(ESP_EMAC(opaque), clk_hz);
}

static void esp32s31_init_sdmmc(Esp32S31MachineState *ms)
{
    MemoryRegion *sys_mem = get_system_memory();

    object_initialize_child(OBJECT(ms), "sdmmc", &ms->sdmmc, TYPE_DWC_SDMMC);
    SysBusDevice *sbd = SYS_BUS_DEVICE(&ms->sdmmc);
    sysbus_realize(sbd, &error_fatal);

    memory_region_add_subregion_overlap(sys_mem, DR_REG_SDMMC_BASE,
                                        sysbus_mmio_get_region(sbd, 0), 0);
    sysbus_connect_irq(sbd, 0,
                       esp32s31_intmatrix_in(ms, S31_ETS_SDIO_HOST_INTR_SOURCE));

    qdev_connect_gpio_out_named(DEVICE(&ms->cnnt), ESP32S31_CNNT_SDMMC_RST_GPIO,
                                0, qemu_allocate_irq(esp32s31_crypto_reset_request,
                                                     DEVICE(&ms->sdmmc), 0));

    DriveInfo *dinfo = drive_get(IF_SD, 0, 0);
    if (dinfo) {
        DeviceState *card = qdev_new(TYPE_SD_CARD);
        qdev_prop_set_drive_err(card, "drive", blk_by_legacy_dinfo(dinfo),
                                &error_fatal);
        SDBus *sd_bus = SD_BUS(qdev_get_child_bus(DEVICE(&ms->sdmmc), "sd-bus"));
        qdev_realize_and_unref(card, BUS(sd_bus), &error_fatal);
    }
}

/*
 * Ethernet MAC at DR_REG_GMAC_BASE.
 *
 * Uses the real ESP32-S31 Synopsys DesignWare EMAC by default (and for
 * `-nic ...,model=esp_emac` or `-nic user`). When `-nic ...,model=open_eth` is
 * explicitly requested, falls back to OpenCores Ethernet for IDF QEMU tests.
 */
static void esp32s31_init_eth(Esp32S31MachineState *ms)
{
    MemoryRegion *sys_mem = get_system_memory();

    DeviceState *open_eth_dev = qemu_create_nic_device("open_eth", false, NULL);
    if (open_eth_dev) {
        SysBusDevice *sbd = SYS_BUS_DEVICE(open_eth_dev);
        sysbus_realize(sbd, &error_fatal);

        MemoryRegion *mr = sysbus_mmio_get_region(sbd, 0);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_EMAC_BASE, mr, 0);
        mr = sysbus_mmio_get_region(sbd, 1);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_EMAC_BASE + 0x400,
                                            mr, 0);

        sysbus_connect_irq(sbd, 0,
                           esp32s31_intmatrix_in(ms,
                                                 S31_ETS_ETH_MAC_INTR_SOURCE));
        return;
    }

    object_initialize_child(OBJECT(ms), "emac", &ms->emac, TYPE_ESP_EMAC);
    DeviceState *emac_dev = DEVICE(&ms->emac);
    qemu_configure_nic_device(emac_dev, true, "esp32s31-emac");
    qdev_prop_set_uint16(emac_dev, "phy-id1", 0x4F51); /* Motorcomm YT8531 */
    qdev_prop_set_uint16(emac_dev, "phy-id2", 0xE91B);
    qdev_prop_set_bit(emac_dev, "support-1000m", true);
    qdev_prop_set_bit(emac_dev, "support-ptp", true);
    qdev_prop_set_uint8(emac_dev, "max-mac-addrs", 8);

    SysBusDevice *sbd = SYS_BUS_DEVICE(&ms->emac);
    sysbus_realize(sbd, &error_fatal);

    memory_region_add_subregion_overlap(sys_mem, DR_REG_EMAC_BASE,
                                        sysbus_mmio_get_region(sbd, 0), 0);
    memory_region_add_subregion_overlap(sys_mem, DR_REG_EMAC_DMA_BASE,
                                        sysbus_mmio_get_region(sbd, 1), 0);
    sysbus_connect_irq(sbd, 0,
                       esp32s31_intmatrix_in(ms, S31_ETS_ETH_MAC_INTR_SOURCE));

    qdev_connect_gpio_out_named(DEVICE(&ms->cnnt), ESP32S31_CNNT_EMAC_RST_GPIO,
                                0, qdev_get_gpio_in_named(emac_dev,
                                                          ESP_EMAC_RESET_GPIO,
                                                          0));
    ms->cnnt.phy_intf_changed = esp32s31_emac_phy_intf_changed;
    ms->cnnt.phy_intf_opaque = &ms->emac;
    ms->cnnt.ptp_clk_changed = esp32s31_emac_ptp_clk_changed;
    ms->cnnt.ptp_clk_opaque = &ms->emac;
}

static void esp32s31_load_firmware(MachineState *machine)
{
    bool rom_loaded = false;

    if (machine->firmware) {
        uint64_t rom_entry = ESP32S31_RESET_ADDRESS;
        int r = load_elf_ram_sym(machine->firmware, NULL, NULL, NULL,
                                 &rom_entry, NULL, NULL, NULL, 0,
                                 EM_RISCV, 1, 0, NULL, false, NULL);
        if (r > 0) {
            qemu_log("Loaded ROM ELF, entry 0x%08" PRIx64 "\n", rom_entry);
            rom_loaded = true;
        } else {
            int size = load_image_targphys_as(machine->firmware,
                                              ESP32S31_RESET_ADDRESS,
                                              ESP32S31_IROM_SIZE,
                                              &address_space_memory);
            if (size >= 0) {
                rom_loaded = true;
            } else {
                error_report("Error: could not load -bios '%s'",
                             machine->firmware);
                exit(1);
            }
        }
    }

    if (!rom_loaded) {
        char *rom_binary = qemu_find_file(QEMU_FILE_TYPE_BIOS,
                                          "esp32s31-rom.bin");
        if (rom_binary != NULL) {
            ssize_t size = get_image_size(rom_binary);
            if (size > 0) {
                uint8_t *rom_buf = g_malloc(size);
                if (load_image_size(rom_binary, rom_buf, size) == size) {
                    rom_add_blob_fixed("esp32s31-rom.bin", rom_buf, size,
                                       ESP32S31_RESET_ADDRESS);
                    rom_loaded = true;
                }
                g_free(rom_buf);
            }
            g_free(rom_binary);
        }
    }

    if (machine->kernel_filename) {
        uint64_t elf_entry = 0;
        int r = load_elf_ram_sym(machine->kernel_filename, NULL, NULL, NULL,
                                 &elf_entry, NULL, NULL, NULL, 0,
                                 EM_RISCV, 1, 0, NULL, false, NULL);
        if (r > 0) {
            qemu_log("Loaded kernel ELF at 0x%08" PRIx64 "\n", elf_entry);
        } else {
            error_report("Error: could not load kernel '%s'",
                         machine->kernel_filename);
            exit(1);
        }
    } else if (!rom_loaded) {
        error_report("Error: no ROM, -bios, or -kernel specified "
                     "(esp32s31-rom.bin not found)");
        exit(1);
    }
}

static void esp32s31_machine_init(MachineState *machine)
{
    Esp32S31MachineState *ms = ESP32S31_MACHINE(machine);
    const struct MemmapEntry *memmap = esp32s31_memmap;
    MemoryRegion *sys_mem = get_system_memory();
    BlockBackend *blk = NULL;

    DriveInfo *dinfo = drive_get(IF_MTD, 0, 0);
    if (dinfo) {
        qemu_log("Adding SPI flash device\n");
        blk = blk_by_legacy_dinfo(dinfo);
    } else {
        qemu_log("Not initializing SPI Flash\n");
    }

    ms->num_cpus = machine->smp.cpus;
    ms->core1_reset_pending = true;
    timer_init_ns(&ms->core1_reset_hold, QEMU_CLOCK_VIRTUAL,
                  esp32s31_core1_reset_hold_done, ms);

    for (unsigned i = 0; i < ms->num_cpus; i++) {
        char name[40];

        snprintf(name, sizeof(name), "cpu%u", i);
        object_initialize_child(OBJECT(ms), name, &ms->cpu[i],
                                TYPE_ESP_RISCV_CPU);
        DeviceState *cpu_dev = DEVICE(&ms->cpu[i]);
        qdev_prop_set_uint64(cpu_dev, "resetvec", ESP32S31_RESET_ADDRESS);
        qdev_prop_set_uint32(cpu_dev, "hartid-base", i);
        qdev_prop_set_uint32(cpu_dev, "mvendorid", 0x612);
        qdev_prop_set_uint64(cpu_dev, "marchid", 0x80000003);
        qdev_prop_set_uint64(cpu_dev, "mimpid", 1);
        qdev_prop_set_bit(cpu_dev, "has-pma", true);
        qdev_prop_set_bit(cpu_dev, "clic-ext-irq", true);
        qdev_prop_set_uint8(cpu_dev, "clic-thresh-pad", 0x0f);

        CPURISCVState *env = &ms->cpu[i].parent_obj.env;
        /*
         * TYPE_ESP_RISCV_CPU inherits TYPE_RISCV_CPU_BASE32, whose post-init
         * defaults enable RVD and RVH. Set the exact ESP32-S31 MISA mask
         * (RV32IMAFC + S/U for Sv32) so C.FSDSP never shadows Zcmp encodings
         * when mstatus.FS is non-zero.
         */
        env->misa_ext = RVI | RVM | RVA | RVF | RVC | RVS | RVU;
        env->misa_ext_mask = env->misa_ext;
        Object *cpu_obj = OBJECT(&ms->cpu[i]);
        if (tcg_enabled()) {
            object_property_set_bool(cpu_obj, "zca", true, &error_abort);
            object_property_set_bool(cpu_obj, "zcb", true, &error_abort);
            object_property_set_bool(cpu_obj, "zcmp", true, &error_abort);
            object_property_set_bool(cpu_obj, "zcmt", true, &error_abort);
            object_property_set_bool(cpu_obj, "zcd", false, &error_abort);
            object_property_set_bool(cpu_obj, "zcf", true, &error_abort);
            object_property_set_bool(cpu_obj, "zicsr", true, &error_abort);
            object_property_set_bool(cpu_obj, "xesploop", true, &error_abort);
            if (i == 1) {
                object_property_set_bool(cpu_obj, "xespv2p2", true,
                                         &error_abort);
            }
        }

        CPUState *cs = CPU(&ms->cpu[i]);
        snprintf(name, sizeof(name), "esp32s31.cpu%u-mem", i);
        memory_region_init(&ms->cpu_mem[i], OBJECT(ms), name, UINT32_MAX);

        MemoryRegion *sysmem_view = g_new(MemoryRegion, 1);
        snprintf(name, sizeof(name), "esp32s31.cpu%u-sysmem", i);
        memory_region_init_alias(sysmem_view, OBJECT(ms), name, sys_mem, 0,
                                 UINT32_MAX);
        memory_region_add_subregion_overlap(&ms->cpu_mem[i], 0, sysmem_view, 0);

        cs->num_ases = 1;
        cpu_address_space_init(cs, 0, "cpu-memory", &ms->cpu_mem[i]);
        cs->memory = &ms->cpu_mem[i];

        /* HP_SYS_CLKRST holds core1 in reset until core0 releases it */
        cs->start_powered_off = (i != 0);
        ms->cpu[i].stalled = (i != 0);
    }

    MemoryRegion *irom = g_new(MemoryRegion, 1);
    memory_region_init_ram(irom, NULL, "esp32s31.irom",
                           memmap[ESP32S31_MEMREGION_IROM].size, &error_fatal);
    memory_region_add_subregion(sys_mem, memmap[ESP32S31_MEMREGION_IROM].base,
                                irom);

    MemoryRegion *iram = g_new(MemoryRegion, 1);
    memory_region_init_ram(iram, NULL, "esp32s31.iram",
                           memmap[ESP32S31_MEMREGION_IRAM].size, &error_fatal);
    memory_region_add_subregion(sys_mem, memmap[ESP32S31_MEMREGION_IRAM].base,
                                iram);

    MemoryRegion *lpram = g_new(MemoryRegion, 1);
    memory_region_init_ram(lpram, NULL, "esp32s31.lpram",
                           memmap[ESP32S31_MEMREGION_LPRAM].size, &error_fatal);
    memory_region_add_subregion(sys_mem, memmap[ESP32S31_MEMREGION_LPRAM].base,
                                lpram);

    /* Cache controller owns the cached flash window and its non-cacheable alias */
    object_initialize_child(OBJECT(machine), "cache", &ms->cache,
                            TYPE_ESP32S31_CACHE);
    sysbus_realize(SYS_BUS_DEVICE(&ms->cache), &error_fatal);
    memory_region_add_subregion_overlap(sys_mem, DR_REG_CACHE_BASE,
        sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->cache), 0), 0);
    memory_region_add_subregion_overlap(sys_mem, ESP32S31_FLASH_WINDOW_BASE,
                                        &ms->cache.flash_win, 0);
    MemoryRegion *flash_nc = g_new(MemoryRegion, 1);
    memory_region_init_alias(flash_nc, OBJECT(machine),
                             "esp32s31.flash_noncache", &ms->cache.flash_win, 0,
                             ESP32S31_FLASH_WINDOW_SIZE);
    memory_region_add_subregion_overlap(sys_mem, ESP32S31_FLASH_NONCACHE_BASE,
                                        flash_nc, 0);

    esp32s31_load_firmware(machine);

    for (unsigned i = 0; i < ms->num_cpus; i++) {
        qdev_realize(DEVICE(&ms->cpu[i]), NULL, &error_fatal);
    }

    qbus_init(&ms->periph_bus, sizeof(ms->periph_bus),
              TYPE_SYSTEM_BUS, DEVICE(&ms->cpu[0]), "esp32s31-periph-bus");

    qdev_init_gpio_in_named(DEVICE(&ms->cpu[0]), esp32s31_reset_request,
                            ESP32S31_RESET_GPIO_NAME, 1);

    qemu_irq core1_run_irq =
        qemu_allocate_irq(esp32s31_core1_run_request, ms, 0);
    qemu_irq core1_stall_irq =
        qemu_allocate_irq(esp32s31_core1_stall_request, ms, 0);
    qemu_irq core1_sw_reset_irq =
        qemu_allocate_irq(esp32s31_core1_sw_reset_request, ms, 0);

    for (int i = 0; i < ESP32S31_UART_COUNT; ++i) {
        char name[16];
        snprintf(name, sizeof(name), "uart%d", i);
        object_initialize_child(OBJECT(machine), name, &ms->uart[i],
                                TYPE_ESP32P4_UART);
        snprintf(name, sizeof(name), "serial%d", i);
        object_property_add_alias(OBJECT(machine), name,
                                  OBJECT(&ms->uart[i]), "chardev");
        qdev_prop_set_chr(DEVICE(&ms->uart[i]), "chardev", serial_hd(i));
    }

    for (unsigned i = 0; i < ms->num_cpus; i++) {
        char name[24];
        snprintf(name, sizeof(name), "intmatrix%u", i);
        object_initialize_child(OBJECT(machine), name, &ms->intmatrix[i],
                                TYPE_ESP32S31_INTMATRIX);
    }
    object_initialize_child(OBJECT(machine), "gpio", &ms->gpio,
                            TYPE_ESP32S31_GPIO);
    object_initialize_child(OBJECT(machine), "timg0", &ms->timg[0],
                            TYPE_ESP32P4_TIMG);
    object_initialize_child(OBJECT(machine), "timg1", &ms->timg[1],
                            TYPE_ESP32P4_TIMG);
    for (int i = 0; i < 2; i++) {
        ESPTimgState *timg = ESP_TIMG(&ms->timg[i]);
        timg->xtal_freq = ESP32S31_XTAL_FREQ_HZ;
        timg->wdt_clk_is_xtal = true;
        for (size_t c = 0; c < ARRAY_SIZE(timg->cali_osc_freq); c++) {
            timg->cali_osc_freq[c] = 136000;
        }
    }
    object_initialize_child(OBJECT(machine), "systimer", &ms->systimer,
                            TYPE_ESP32P4_SYSTIMER);
    object_initialize_child(OBJECT(machine), "spi_mem", &ms->spi_mem,
                            TYPE_ESP32S31_SPI_MEM);
    object_initialize_child(OBJECT(machine), "psram_mem", &ms->psram_mem,
                            TYPE_ESP32S31_PSRAM_MEM);
    object_initialize_child(OBJECT(machine), "spi1", &ms->spi1,
                            TYPE_ESP32P4_SPI);
    object_initialize_child(OBJECT(machine), "spi2", &ms->spi2,
                            TYPE_ESP_GPSPI);
    object_initialize_child(OBJECT(machine), "spi3", &ms->spi3,
                            TYPE_ESP_GPSPI);
    object_initialize_child(OBJECT(machine), "hp_sys_clkrst",
                            &ms->hp_sys_clkrst, TYPE_ESP32S31_HP_SYS_CLKRST);
    object_initialize_child(OBJECT(machine), "hp_system",
                            &ms->hp_system, TYPE_ESP32S31_HP_SYSTEM);
    object_initialize_child(OBJECT(machine), "lp", &ms->lp, TYPE_ESP32S31_LP);
    object_initialize_child(OBJECT(machine), "jtag", &ms->jtag,
                            TYPE_ESP32S31_JTAG);
    object_initialize_child(OBJECT(machine), "cnnt", &ms->cnnt,
                            TYPE_ESP32S31_CNNT);
    object_initialize_child(OBJECT(machine), "modem_lpcon", &ms->modem_lpcon,
                            TYPE_ESP32C6_MODEM);
    object_initialize_child(OBJECT(machine), "i2c_ana_mst", &ms->i2c_ana_mst,
                            TYPE_ESP32C5_I2C_ANA_MST);
    object_initialize_child(OBJECT(machine), "axi_gdma", &ms->axi_gdma,
                            TYPE_ESP32S31_AXI_GDMA);
    object_initialize_child(OBJECT(machine), "sha", &ms->sha, TYPE_ESP32P4_SHA);
    object_initialize_child(OBJECT(machine), "aes", &ms->aes, TYPE_ESP32P4_AES);
    object_initialize_child(OBJECT(machine), "rsa", &ms->rsa, TYPE_ESP32P4_RSA);
    object_initialize_child(OBJECT(machine), "ecc", &ms->ecc, TYPE_ESP32S31_ECC);
    object_initialize_child(OBJECT(machine), "ecdsa", &ms->ecdsa,
                            TYPE_ESP32S31_ECDSA);
    object_initialize_child(OBJECT(machine), "efuse", &ms->efuse,
                            TYPE_ESP32S31_EFUSE);

    /* Interrupt matrix + per-hart CLIC views */
    const hwaddr intmatrix_base[ESP32S31_CPU_COUNT] = {
        DR_REG_INTERRUPT_CORE0_BASE, DR_REG_INTERRUPT_CORE1_BASE
    };
    for (unsigned i = 0; i < ms->num_cpus; i++) {
        object_property_set_link(OBJECT(&ms->intmatrix[i]), "cpu",
                                 OBJECT(&ms->cpu[i]), &error_abort);
        sysbus_realize(SYS_BUS_DEVICE(&ms->intmatrix[i]), &error_fatal);

        MemoryRegion *map_mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->intmatrix[i]), 0);
        memory_region_add_subregion_overlap(sys_mem, intmatrix_base[i],
                                            map_mr, 0);

        MemoryRegion *clic_mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->intmatrix[i]), 1);
        MemoryRegion *sclic_mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->intmatrix[i]), 2);

        for (unsigned view = 0; view < ms->num_cpus; view++) {
            const hwaddr base = (view == i) ? DR_REG_CLIC_BASE
                                            : DR_REG_CLIC_CORE1_BASE;
            const hwaddr sbase = (view == i) ? DR_REG_SCLIC_BASE
                                             : DR_REG_SCLIC_CORE1_BASE;
            MemoryRegion *mr;
            MemoryRegion *smr;

            if (view == i) {
                mr = clic_mr;
                smr = sclic_mr;
            } else {
                char name[48];
                snprintf(name, sizeof(name), "esp32s31.clic%u-from-cpu%u",
                         i, view);
                mr = g_new(MemoryRegion, 1);
                memory_region_init_alias(mr, OBJECT(machine), name, clic_mr, 0,
                                         memory_region_size(clic_mr));
                snprintf(name, sizeof(name), "esp32s31.sclic%u-from-cpu%u",
                         i, view);
                smr = g_new(MemoryRegion, 1);
                memory_region_init_alias(smr, OBJECT(machine), name, sclic_mr,
                                         0, memory_region_size(sclic_mr));
            }
            memory_region_add_subregion_overlap(&ms->cpu_mem[view], base,
                                                mr, 1);
            memory_region_add_subregion_overlap(&ms->cpu_mem[view], sbase,
                                                smr, 1);
        }

        for (int line = 0; line <= ESP32S31_CPU_INT_COUNT; line++) {
            qemu_irq cpu_input = qdev_get_gpio_in_named(DEVICE(&ms->cpu[i]),
                                                        ESP_CPU_IRQ_LINES_NAME,
                                                        line);
            qdev_connect_gpio_out_named(DEVICE(&ms->intmatrix[i]),
                                        ESP32S31_INT_MATRIX_OUTPUT_NAME,
                                        line, cpu_input);
        }
    }

    /* UARTs */
    {
        const hwaddr uart_base[] = {
            DR_REG_UART0_BASE, DR_REG_UART1_BASE,
            DR_REG_UART2_BASE, DR_REG_UART3_BASE,
        };
        for (int i = 0; i < ESP32S31_UART_COUNT; ++i) {
            sysbus_realize(SYS_BUS_DEVICE(&ms->uart[i]), &error_fatal);
            MemoryRegion *mr =
                sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->uart[i]), 0);
            memory_region_add_subregion_overlap(sys_mem, uart_base[i], mr, 0);
            sysbus_connect_irq(SYS_BUS_DEVICE(&ms->uart[i]), 0,
                               esp32s31_intmatrix_in(ms,
                                   S31_ETS_UART0_INTR_SOURCE + i));
        }
    }

    /* USB Serial JTAG */
    {
        if (serial_hd(ESP32S31_UART_COUNT)) {
            qdev_prop_set_chr(DEVICE(&ms->jtag), "chardev",
                              serial_hd(ESP32S31_UART_COUNT));
        }
        sysbus_realize(SYS_BUS_DEVICE(&ms->jtag), &error_fatal);
        MemoryRegion *mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->jtag), 0);
        memory_region_add_subregion_overlap(sys_mem,
                                            DR_REG_USB_SERIAL_JTAG_BASE, mr, 0);
        sysbus_connect_irq(SYS_BUS_DEVICE(&ms->jtag), 0,
                           esp32s31_intmatrix_in(ms,
                               S31_ETS_USB_SERIAL_JTAG_INTR_SOURCE));
    }

    /* GPIO + IO_MUX */
    {
        sysbus_realize(SYS_BUS_DEVICE(&ms->gpio), &error_fatal);
        MemoryRegion *mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->gpio), 0);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_GPIO_BASE, mr, 0);
        MemoryRegion *iomux =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->gpio), 1);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_IO_MUX_BASE,
                                            iomux, 0);
    }

    /* SPI1 — flash access path used by ROM and bootloader */
    {
        ms->spi1.parent.xts_aes = NULL;
        sysbus_realize(SYS_BUS_DEVICE(&ms->spi1), &error_fatal);
        MemoryRegion *mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->spi1), 0);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_SPI1_BASE, mr, 0);
        sysbus_connect_irq(SYS_BUS_DEVICE(&ms->spi1), 0,
                           esp32s31_intmatrix_in(ms,
                               S31_ETS_MSPI_FLASH_INTR_SOURCE));
        if (blk) {
            esp32s31_init_spi_flash(ms, blk);
        }
    }

    /* SPI0 MEM controller — flash MMU into the cached flash window */
    {
        ms->spi_mem.flash_blk = blk;
        ms->spi_mem.flash_win_mr = &ms->cache.flash_win;
        sysbus_realize(SYS_BUS_DEVICE(&ms->spi_mem), &error_fatal);
        MemoryRegion *mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->spi_mem), 0);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_FLASH_SPI0_BASE,
                                            mr, 0);
    }

    /* PSRAM MSPI (SPI_MEM_S) — MMU regs + 64 MB cached/non-cacheable windows */
    {
        sysbus_realize(SYS_BUS_DEVICE(&ms->psram_mem), &error_fatal);
        MemoryRegion *mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->psram_mem), 0);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_PSRAM_MSPI0_BASE,
                                            mr, 0);
        MemoryRegion *mspi1_mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->psram_mem), 1);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_PSRAM_MSPI1_BASE,
                                            mspi1_mr, 0);
        memory_region_add_subregion_overlap(sys_mem, ESP32S31_PSRAM_WINDOW_BASE,
                                            &ms->psram_mem.psram, 0);
        MemoryRegion *psram_nc = g_new(MemoryRegion, 1);
        memory_region_init_alias(psram_nc, OBJECT(machine),
                                 "esp32s31.psram_noncache",
                                 &ms->psram_mem.psram, 0,
                                 ESP32S31_PSRAM_WINDOW_SIZE);
        memory_region_add_subregion_overlap(sys_mem,
                                            ESP32S31_PSRAM_NONCACHE_BASE,
                                            psram_nc, 0);
    }

    /* HP_SYS_CLKRST — clock mux, CPU divider, TIMG0 cali mux, core1 gate */
    {
        ms->hp_sys_clkrst.clk_changed = esp32s31_cpu_clk_changed;
        ms->hp_sys_clkrst.clk_changed_opaque = ms;
        ms->hp_sys_clkrst.tgrt_cali_changed = esp32s31_tgrt_cali_changed;
        ms->hp_sys_clkrst.tgrt_cali_opaque = ms;
        sysbus_realize(SYS_BUS_DEVICE(&ms->hp_sys_clkrst), &error_fatal);
        MemoryRegion *mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->hp_sys_clkrst), 0);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_HP_SYS_CLKRST_BASE,
                                            mr, 0);
        qdev_connect_gpio_out_named(DEVICE(&ms->hp_sys_clkrst),
            ESP32S31_HP_SYS_CLKRST_CORE1_RUN_GPIO, 0, core1_run_irq);
        DeviceState *crypto_devs[ESP32S31_CRYPTO_RST_COUNT] = {
            [ESP32S31_CRYPTO_RST_AES]   = DEVICE(&ms->aes),
            [ESP32S31_CRYPTO_RST_SHA]   = DEVICE(&ms->sha),
            [ESP32S31_CRYPTO_RST_RSA]   = DEVICE(&ms->rsa),
            [ESP32S31_CRYPTO_RST_ECC]   = DEVICE(&ms->ecc),
            [ESP32S31_CRYPTO_RST_ECDSA] = DEVICE(&ms->ecdsa),
        };
        for (int i = 0; i < ESP32S31_CRYPTO_RST_COUNT; i++) {
            qdev_connect_gpio_out_named(DEVICE(&ms->hp_sys_clkrst),
                ESP32S31_HP_SYS_CLKRST_CRYPTO_RST_GPIO, i,
                qemu_allocate_irq(esp32s31_crypto_reset_request,
                                  crypto_devs[i], 0));
        }
    }

    /* HP_SYSTEM + HP_ALIVE_SYS */
    {
        sysbus_realize(SYS_BUS_DEVICE(&ms->hp_system), &error_fatal);
        MemoryRegion *mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->hp_system), 0);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_HP_SYS_BASE, mr, 0);
        MemoryRegion *alive_mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->hp_system), 1);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_HP_ALIVE_SYS_BASE,
                                            alive_mr, 0);

        for (int i = 0; i < ESP32S31_HP_SYSTEM_CPU_INTR_COUNT; i++) {
            sysbus_connect_irq(SYS_BUS_DEVICE(&ms->hp_system), i,
                               esp32s31_intmatrix_in(ms,
                                   S31_ETS_FROM_CPU_INTR0_SOURCE + i));
        }
    }

    /* LP domain */
    {
        ms->lp.clk_changed = esp32s31_cpu_clk_changed;
        ms->lp.clk_changed_opaque = ms;
        sysbus_realize(SYS_BUS_DEVICE(&ms->lp), &error_fatal);
        MemoryRegion *mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->lp), 0);
        memory_region_add_subregion_overlap(sys_mem, ESP32S31_LP_BASE, mr, 0);
        qdev_connect_gpio_out_named(DEVICE(&ms->lp), ESP32S31_LP_RESET_GPIO, 0,
                                    qdev_get_gpio_in_named(DEVICE(&ms->cpu[0]),
                                        ESP32S31_RESET_GPIO_NAME, 0));
        qdev_connect_gpio_out_named(DEVICE(&ms->lp),
            ESP32S31_LP_CORE1_STALL_GPIO, 0, core1_stall_irq);
        qdev_connect_gpio_out_named(DEVICE(&ms->lp),
            ESP32S31_LP_CORE1_SW_RESET_GPIO, 0, core1_sw_reset_irq);
    }

    /* MODEM_LPCON + I2C_ANA_MST (analog regi2c clock gate & register bus) */
    {
        sysbus_realize(SYS_BUS_DEVICE(&ms->modem_lpcon), &error_fatal);
        MemoryRegion *mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->modem_lpcon), 0);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_MODEM_LPCON_BASE,
                                            mr, 0);

        sysbus_realize(SYS_BUS_DEVICE(&ms->i2c_ana_mst), &error_fatal);
        mr = sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->i2c_ana_mst), 0);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_I2C_ANA_MST_BASE,
                                            mr, 0);
    }

    /* eFuse — priority 1 to win over the LP domain window */
    {
        sysbus_realize(SYS_BUS_DEVICE(&ms->efuse), &error_fatal);
        MemoryRegion *mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->efuse), 0);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_EFUSE_BASE, mr, 1);
        sysbus_connect_irq(SYS_BUS_DEVICE(&ms->efuse), 0,
                           esp32s31_intmatrix_in(ms,
                               S31_ETS_LP_EFUSE_INTR_SOURCE));
    }

    /* AXI DMA, used by AES, SHA, SPI2, and SPI3 */
    {
        object_property_set_link(OBJECT(&ms->axi_gdma), "soc_mr",
                                 OBJECT(sys_mem), &error_abort);
        sysbus_realize(SYS_BUS_DEVICE(&ms->axi_gdma), &error_fatal);
        MemoryRegion *mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->axi_gdma), 0);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_AXI_DMA_BASE,
                                            mr, 0);
        for (int i = 0; i < ESP32P4_AXI_GDMA_CHANNEL_COUNT; i++) {
            qdev_connect_gpio_out_named(DEVICE(&ms->axi_gdma),
                ESP_GDMA_IRQ_IN_NAME, i,
                esp32s31_intmatrix_in(ms,
                    S31_ETS_AXI_PDMA_IN_CH0_INTR_SOURCE + i));
            qdev_connect_gpio_out_named(DEVICE(&ms->axi_gdma),
                ESP_GDMA_IRQ_OUT_NAME, i,
                esp32s31_intmatrix_in(ms,
                    S31_ETS_AXI_PDMA_OUT_CH0_INTR_SOURCE + i));
        }
    }

    /* GP-SPI2 and GP-SPI3 */
    {
        struct {
            ESPGpspiState *dev;
            const char *bus_name;
            hwaddr base;
            int irq_src;
            uint32_t cs_count;
            uint32_t gdma_periph;
            bool has_sct;
        } gpspi_cfg[] = {
            { &ms->spi2, "spi2", DR_REG_GPSPI2_BASE, S31_ETS_SPI2_INTR_SOURCE,
              6, GDMA_SPI2, true },
            { &ms->spi3, "spi3", DR_REG_GPSPI3_BASE, S31_ETS_SPI3_INTR_SOURCE,
              3, GDMA_SPI3, false },
        };

        for (size_t i = 0; i < ARRAY_SIZE(gpspi_cfg); i++) {
            DeviceState *dev = DEVICE(gpspi_cfg[i].dev);
            SysBusDevice *sbd = SYS_BUS_DEVICE(gpspi_cfg[i].dev);

            qdev_prop_set_string(dev, "bus-name", gpspi_cfg[i].bus_name);
            qdev_prop_set_uint32(dev, "cs-count", gpspi_cfg[i].cs_count);
            qdev_prop_set_uint32(dev, "gdma-periph", gpspi_cfg[i].gdma_periph);
            qdev_prop_set_bit(dev, "has-sct", gpspi_cfg[i].has_sct);
            qdev_prop_set_uint32(dev, "date", ESP_GPSPI_S31_DATE);
            object_property_set_link(OBJECT(dev), "gdma",
                                     OBJECT(&ms->axi_gdma), &error_abort);
            sysbus_realize(sbd, &error_fatal);
            memory_region_add_subregion_overlap(sys_mem, gpspi_cfg[i].base,
                                                sysbus_mmio_get_region(sbd, 0),
                                                0);
            sysbus_connect_irq(sbd, 0,
                               esp32s31_intmatrix_in(ms, gpspi_cfg[i].irq_src));
            qdev_connect_gpio_out_named(DEVICE(&ms->hp_sys_clkrst),
                ESP32S31_HP_SYS_CLKRST_GPSPI_RST_GPIO, i,
                qemu_allocate_irq(esp32s31_crypto_reset_request, dev, 0));
        }
    }

    /* SHA */
    {
        ms->sha.parent.parent.gdma = ESP_GDMA(&ms->axi_gdma);
        sysbus_realize(SYS_BUS_DEVICE(&ms->sha), &error_fatal);
        MemoryRegion *mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->sha), 0);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_SHA_BASE, mr, 0);
        sysbus_connect_irq(SYS_BUS_DEVICE(&ms->sha), 0,
                           esp32s31_intmatrix_in(ms, S31_ETS_SHA_INTR_SOURCE));
    }

    /* AES */
    {
        ms->aes.parent.gdma = ESP_GDMA(&ms->axi_gdma);
        sysbus_realize(SYS_BUS_DEVICE(&ms->aes), &error_fatal);
        MemoryRegion *mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->aes), 0);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_AES_BASE, mr, 0);
        sysbus_connect_irq(SYS_BUS_DEVICE(&ms->aes), 0,
                           esp32s31_intmatrix_in(ms, S31_ETS_AES_INTR_SOURCE));
    }

    /* RSA */
    {
        sysbus_realize(SYS_BUS_DEVICE(&ms->rsa), &error_fatal);
        MemoryRegion *mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->rsa), 0);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_RSA_BASE, mr, 0);
        sysbus_connect_irq(SYS_BUS_DEVICE(&ms->rsa), 0,
                           esp32s31_intmatrix_in(ms, S31_ETS_RSA_INTR_SOURCE));
    }

    /* ECC */
    {
        sysbus_realize(SYS_BUS_DEVICE(&ms->ecc), &error_fatal);
        MemoryRegion *mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->ecc), 0);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_ECC_MULT_BASE,
                                            mr, 0);
        sysbus_connect_irq(SYS_BUS_DEVICE(&ms->ecc), 0,
                           esp32s31_intmatrix_in(ms, S31_ETS_ECC_INTR_SOURCE));
    }

    /* ECDSA */
    {
        sysbus_realize(SYS_BUS_DEVICE(&ms->ecdsa), &error_fatal);
        MemoryRegion *mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->ecdsa), 0);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_ECDSA_BASE, mr, 0);
        sysbus_connect_irq(SYS_BUS_DEVICE(&ms->ecdsa), 0,
                           esp32s31_intmatrix_in(ms,
                               S31_ETS_ECDSA_INTR_SOURCE));
    }

    /* Timer Groups */
    for (int tg = 0; tg < 2; tg++) {
        sysbus_realize(SYS_BUS_DEVICE(&ms->timg[tg]), &error_fatal);
        MemoryRegion *mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->timg[tg]), 0);
        const hwaddr timg_base[] = {
            DR_REG_TIMERGROUP0_BASE, DR_REG_TIMERGROUP1_BASE
        };
        memory_region_add_subregion_overlap(sys_mem, timg_base[tg], mr, 0);

        const int tg0_src[] = {
            S31_ETS_TG0_T0_INTR_SOURCE, S31_ETS_TG0_T1_INTR_SOURCE,
            S31_ETS_TG0_WDT_LEVEL_INTR_SOURCE
        };
        const int tg1_src[] = {
            S31_ETS_TG1_T0_INTR_SOURCE, S31_ETS_TG1_T1_INTR_SOURCE,
            S31_ETS_TG1_WDT_LEVEL_INTR_SOURCE
        };
        const int *src = tg == 0 ? tg0_src : tg1_src;

        qdev_connect_gpio_out_named(DEVICE(&ms->timg[tg]),
                                    ESP32P4_T0_IRQ_INTERRUPT, 0,
                                    esp32s31_intmatrix_in(ms, src[0]));
        qdev_connect_gpio_out_named(DEVICE(&ms->timg[tg]),
                                    ESP32P4_T1_IRQ_INTERRUPT, 0,
                                    esp32s31_intmatrix_in(ms, src[1]));
        qdev_connect_gpio_out_named(DEVICE(&ms->timg[tg]),
                                    ESP32P4_WDT_IRQ_INTERRUPT, 0,
                                    esp32s31_intmatrix_in(ms, src[2]));

        const int wdt_reset_reason =
            tg == 0 ? ESP32S31_CORE_MWDT0 : ESP32S31_CORE_MWDT1;
        qdev_connect_gpio_out_named(DEVICE(&ms->timg[tg]),
                                    ESP32P4_WDT_IRQ_RESET, 0,
                                    qdev_get_gpio_in(DEVICE(&ms->lp),
                                                     wdt_reset_reason));
    }

    /* System timer */
    {
        sysbus_realize(SYS_BUS_DEVICE(&ms->systimer), &error_fatal);
        MemoryRegion *mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->systimer), 0);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_SYSTIMER_BASE,
                                            mr, 0);
        for (int i = 0; i < ESP_SYSTIMER_IRQ_COUNT; i++) {
            sysbus_connect_irq(SYS_BUS_DEVICE(&ms->systimer), i,
                               esp32s31_intmatrix_in(ms,
                                   S31_ETS_SYSTIMER_TARGET0_INTR_SOURCE + i));
        }
    }

    /* CNNT_SYS_REG + CNNT_PAD_CTRL */
    {
        sysbus_realize(SYS_BUS_DEVICE(&ms->cnnt), &error_fatal);
        MemoryRegion *sys_mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->cnnt), 0);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_CNNT_SYS_BASE,
                                            sys_mr, 0);
        MemoryRegion *pad_mr =
            sysbus_mmio_get_region(SYS_BUS_DEVICE(&ms->cnnt), 1);
        memory_region_add_subregion_overlap(sys_mem, DR_REG_CNNT_PAD_CTRL_BASE,
                                            pad_mr, 0);
    }

    esp32s31_init_sdmmc(ms);
    esp32s31_init_eth(ms);

    create_unimplemented_device("esp32s31.peripherals",
                                ESP32S31_PERIPH_START_ADDR,
                                ESP32S31_PERIPH_SIZE);
    create_unimplemented_device("esp32s31.clic_area", 0x10000000, 0x01000000);
    create_unimplemented_device("esp32s31.cpu_peri", 0x2C000000, 0x02000000);
}

static void esp32s31_machine_class_init(ObjectClass *oc, void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);
    mc->desc = "Espressif ESP32-S31 machine";
    mc->default_cpu_type = TYPE_ESP_RISCV_CPU;
    mc->init = esp32s31_machine_init;
    /* Both HP cores; -smp 1 brings up core0 only */
    mc->min_cpus = 1;
    mc->max_cpus = ESP32S31_CPU_COUNT;
    mc->default_cpus = ESP32S31_CPU_COUNT;
    mc->default_ram_size = ESP32S31_IRAM_SIZE;
}

static const TypeInfo esp32s31_info = {
    .name = TYPE_ESP32S31_MACHINE,
    .parent = TYPE_MACHINE,
    .instance_size = sizeof(Esp32S31MachineState),
    .class_init = esp32s31_machine_class_init,
};

static void esp32s31_machine_type_init(void)
{
    type_register_static(&esp32s31_info);
}

type_init(esp32s31_machine_type_init)
