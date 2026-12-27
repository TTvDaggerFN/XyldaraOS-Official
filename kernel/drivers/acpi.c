/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* ACPI RSDP, RSDT/XSDT and MADT discovery (read-only, identity-mapped). */
#include "kernel.h"
#include "io.h"

#define ACPI_MAX_RSDP_BYTES  4096u
#define ACPI_MAX_ROOT_BYTES  1048576u
#define ACPI_MAX_MADT_BYTES  65536u

static AcpiInfo g_acpi;

static u16 acpi_read16(const u8 *p) {
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}

static u32 acpi_read32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static u64 acpi_read64(const u8 *p) {
    return (u64)acpi_read32(p) | ((u64)acpi_read32(p + 4) << 32);
}

static int acpi_checksum_ok(const u8 *p, u32 len) {
    u8 sum = 0;
    u32 i;

    for (i = 0; i < len; i++) {
        sum = (u8)(sum + p[i]);
    }
    return sum == 0u;
}

static int acpi_parse_madt(const u8 *madt, u32 len) {
    u32 offset = 44u;

    g_acpi.local_apic_base = acpi_read32(madt + 36);
    g_acpi.madt_flags = acpi_read32(madt + 40);

    while (offset < len) {
        u8 type;
        u8 entry_len;

        if (len - offset < 2u) return -1;
        type = madt[offset];
        entry_len = madt[offset + 1u];
        if (entry_len < 2u || (u32)entry_len > len - offset) return -1;

        if (type == 0u) {
            /* Processor Local APIC: uid, apic_id, flags. */
            u8 apic_id;
            u32 flags;
            if (entry_len < 8u) return -1;
            apic_id = madt[offset + 3u];
            flags = acpi_read32(madt + offset + 4u);
            if ((flags & 1u) != 0u) {
                g_acpi.enabled_cpus++;
                if (g_acpi.stored_cpus < ACPI_MAX_CPUS) {
                    g_acpi.lapic_ids[g_acpi.stored_cpus++] = apic_id;
                }
                if (apic_id == g_acpi.bsp_apic_id) {
                    g_acpi.bsp_listed = 1;
                }
            }
        } else if (type == 1u) {
            /* I/O APIC: id, reserved, address, global system interrupt base. */
            if (entry_len < 12u) return -1;
            if (g_acpi.ioapic_count < ACPI_MAX_IOAPICS) {
                AcpiIoApic *io = &g_acpi.ioapics[g_acpi.ioapic_count++];
                io->id = madt[offset + 2u];
                io->base = (u64)acpi_read32(madt + offset + 4u);
                io->gsi_base = acpi_read32(madt + offset + 8u);
            }
        } else if (type == 2u) {
            /* Interrupt Source Override: bus, source IRQ, GSI, flags. */
            if (entry_len < 10u) return -1;
            if (g_acpi.override_count < ACPI_MAX_OVERRIDES) {
                AcpiIrqOverride *ov = &g_acpi.overrides[g_acpi.override_count++];
                ov->bus = madt[offset + 2u];
                ov->source_irq = madt[offset + 3u];
                ov->gsi = acpi_read32(madt + offset + 4u);
                ov->flags = acpi_read16(madt + offset + 8u);
            }
        } else if (type == 5u) {
            /* Local APIC Address Override (64-bit). */
            u64 base;
            if (entry_len < 12u) return -1;
            base = acpi_read64(madt + offset + 4u);
            if (base != 0u) {
                g_acpi.local_apic_base = base;
            }
        }
        offset += (u32)entry_len;
    }
    return 0;
}

static int acpi_find_madt(u64 rsdp_addr) {
    const u8 *rsdp;
    const u8 *root;
    u64 limit = vmm_identity_bytes();
    u64 root_addr;
    u32 root_len;
    u32 root_entry_size;
    u32 root_count;
    u32 i;
    int use_xsdt = 0;

    if (rsdp_addr == 0u || rsdp_addr >= limit || limit - rsdp_addr < 36u) {
        return -1;
    }
    rsdp = (const u8 *)(uintptr_t)rsdp_addr;
    if (memcmp(rsdp, "RSD PTR ", 8u) != 0) return -1;
    if (!acpi_checksum_ok(rsdp, 20u)) return -1;
    g_acpi.rsdp_addr = rsdp_addr;
    g_acpi.rsdp_valid = 1;

    root_addr = (u64)acpi_read32(rsdp + 16u);
    if (rsdp[15] >= 2u) {
        u32 rsdp_len = acpi_read32(rsdp + 20u);
        u64 xsdt_addr;
        if (rsdp_len < 36u || rsdp_len > ACPI_MAX_RSDP_BYTES ||
            (u64)rsdp_len > limit - rsdp_addr) {
            return -1;
        }
        if (!acpi_checksum_ok(rsdp, rsdp_len)) return -1;
        xsdt_addr = acpi_read64(rsdp + 24u);
        if (xsdt_addr != 0u) {
            root_addr = xsdt_addr;
            use_xsdt = 1;
        }
    }
    if (root_addr == 0u || root_addr >= limit || limit - root_addr < 36u) {
        return -1;
    }
    root = (const u8 *)(uintptr_t)root_addr;
    if (use_xsdt) {
        if (memcmp(root, "XSDT", 4u) != 0) return -1;
    } else {
        if (memcmp(root, "RSDT", 4u) != 0) return -1;
    }
    root_len = acpi_read32(root + 4u);
    if (root_len < 36u || root_len > ACPI_MAX_ROOT_BYTES ||
        (u64)root_len > limit - root_addr) {
        return -1;
    }
    if (!acpi_checksum_ok(root, root_len)) return -1;
    g_acpi.root_addr = root_addr;
    g_acpi.root_is_xsdt = use_xsdt;

    root_entry_size = use_xsdt ? 8u : 4u;
    root_count = (root_len - 36u) / root_entry_size;
    for (i = 0; i < root_count; i++) {
        const u8 *entry = root + 36u + (u32)i * root_entry_size;
        u64 table_addr = use_xsdt ? acpi_read64(entry) : (u64)acpi_read32(entry);
        const u8 *table;
        u32 table_len;

        if (table_addr == 0u || table_addr >= limit || limit - table_addr < 8u) {
            continue;
        }
        table = (const u8 *)(uintptr_t)table_addr;
        if (memcmp(table, "APIC", 4u) != 0) continue;
        table_len = acpi_read32(table + 4u);
        if (table_len < 44u || table_len > ACPI_MAX_MADT_BYTES ||
            (u64)table_len > limit - table_addr) {
            return -1;
        }
        if (!acpi_checksum_ok(table, table_len)) return -1;
        if (acpi_parse_madt(table, table_len) != 0) return -1;
        g_acpi.madt_addr = table_addr;
        g_acpi.madt_length = table_len;
        g_acpi.madt_found = 1;
        return 0;
    }
    return -1;
}

int acpi_init(void) {
    int rc = -1;

    memset(&g_acpi, 0, sizeof(g_acpi));
    g_acpi.bsp_apic_id = cpu_initial_apic_id();

    if ((g_bootinfo.boot_flags & YEE_BF_RSDP) != 0u && g_bootinfo.rsdp_addr != 0u) {
        rc = acpi_find_madt(g_bootinfo.rsdp_addr);
    }
    if (rc != 0 || !acpi_madt_ready()) {
        kprintf("YEEYEEOS_ACPI madt=none rsdp=0x%llx\n",
                (unsigned long long)g_bootinfo.rsdp_addr);
        kprintf("[KERNEL] ACPI MADT unavailable; PIC/PIT fallback stays active\n");
        return -1;
    }

    kprintf("[KERNEL] ACPI MADT: %u CPU(s), %u IOAPIC(s), %u override(s), LAPIC 0x%llx\n",
            (unsigned)g_acpi.enabled_cpus, (unsigned)g_acpi.ioapic_count,
            (unsigned)g_acpi.override_count,
            (unsigned long long)g_acpi.local_apic_base);
    kprintf("YEEYEEOS_ACPI madt=0x%llx root=%s@0x%llx cpus=%u bsp_apic=%u bsp_listed=%d local_apic=0x%llx ioapics=%u ioapic0=0x%llx overrides=%u\n",
            (unsigned long long)g_acpi.madt_addr,
            g_acpi.root_is_xsdt ? "xsdt" : "rsdt",
            (unsigned long long)g_acpi.root_addr,
            (unsigned)g_acpi.enabled_cpus,
            (unsigned)g_acpi.bsp_apic_id,
            g_acpi.bsp_listed,
            (unsigned long long)g_acpi.local_apic_base,
            (unsigned)g_acpi.ioapic_count,
            (unsigned long long)g_acpi.ioapics[0].base,
            (unsigned)g_acpi.override_count);
    return 0;
}

const AcpiInfo *acpi_info(void) {
    return &g_acpi;
}

int acpi_madt_ready(void) {
    if (!g_acpi.madt_found || g_acpi.enabled_cpus == 0u || !g_acpi.bsp_listed ||
        g_acpi.ioapic_count == 0u) {
        return 0;
    }
    if (g_acpi.local_apic_base == 0u ||
        (g_acpi.local_apic_base & 0xFFFULL) != 0u ||
        g_acpi.local_apic_base + YEE_PAGE_SIZE > vmm_identity_bytes()) {
        return 0;
    }
    return 1;
}

int acpi_irq_route(int irq, u32 *gsi, u16 *flags) {
    u32 i;

    if (gsi == (u32 *)0 || flags == (u16 *)0 || irq < 0) return -1;
    *gsi = (u32)irq;
    *flags = 0u;
    for (i = 0; i < g_acpi.override_count; i++) {
        const AcpiIrqOverride *ov = &g_acpi.overrides[i];
        if (ov->bus == 0u && ov->source_irq == (u8)irq) {
            *gsi = ov->gsi;
            *flags = ov->flags;
            return 0;
        }
    }
    return 0;
}

int acpi_ioapic_for_gsi(u32 gsi, u64 *base, u8 *id, u32 *gsi_base) {
    u32 i;

    if (base == (u64 *)0 || id == (u8 *)0 || gsi_base == (u32 *)0) return -1;
    for (i = 0; i < g_acpi.ioapic_count; i++) {
        const AcpiIoApic *io = &g_acpi.ioapics[i];
        if (gsi >= io->gsi_base && gsi - io->gsi_base < 256u) {
            *base = io->base;
            *id = io->id;
            *gsi_base = io->gsi_base;
            return 0;
        }
    }
    return -1;
}
