/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * Hardware inventory shared by boot-time discovery and the shell `hw` command.
 * Human-readable output goes through klog; machine-readable serial markers are
 * emitted as YEEYEEOS_HW_* / YEEYEEOS_PCI lines for external tools.
 */
#include "kernel.h"
#include "io.h"
#include "../../shared/yee_format.h"

void hw_emit_serial_inventory(void) {
    int i;
    int count = pci_device_count();

    kprintf("YEEYEEOS_HW_BEGIN\n");
    kprintf("YEEYEEOS_HW cpu_vendor=%s\n", cpu_vendor());
    kprintf("YEEYEEOS_HW ram_mib=%llu\n",
            (unsigned long long)(pmm_usable_bytes() >> 20));
    kprintf("YEEYEEOS_HW fb=%ux%u\n",
            (unsigned)g_bootinfo.fb_width, (unsigned)g_bootinfo.fb_height);
    if (g_bootinfo.boot_flags & YEE_BF_RSDP) {
        kprintf("YEEYEEOS_HW rsdp=0x%llx\n", (unsigned long long)g_bootinfo.rsdp_addr);
    } else {
        kprintf("YEEYEEOS_HW rsdp=none\n");
    }
    kprintf("YEEYEEOS_HW pci_truncated=%d\n", pci_was_truncated() ? 1 : 0);
    for (i = 0; i < count; i++) {
        const PciDevice *dev = pci_device_at(i);
        if (dev == (const PciDevice *)0) break;
        kprintf("YEEYEEOS_PCI bus=%u slot=%u func=%u vendor=0x%04x device=0x%04x class=0x%02x%02x%02x\n",
                (unsigned)dev->bus, (unsigned)dev->slot, (unsigned)dev->function,
                (unsigned)dev->vendor_id, (unsigned)dev->device_id,
                (unsigned)dev->class_code, (unsigned)dev->subclass,
                (unsigned)dev->prog_if);
    }
    kprintf("YEEYEEOS_HW_END devices=%d\n", count);
}

void hw_print_report(void) {
    int i;
    int count = pci_device_count();

    klog("HARDWARE INVENTORY");
    klog("CPU: %s / %s", cpu_vendor(), cpu_brand());
    klog("RAM: %llu MB usable (low 4 GiB tracked)",
         (unsigned long long)(pmm_usable_bytes() >> 20));
    klog("FRAMEBUFFER: %ux%u, pitch %u, bpp %u, format %u",
         (unsigned)g_bootinfo.fb_width, (unsigned)g_bootinfo.fb_height,
         (unsigned)g_bootinfo.fb_pitch, (unsigned)g_bootinfo.fb_bpp,
         (unsigned)g_bootinfo.fb_format);
    if (g_bootinfo.boot_flags & YEE_BF_RSDP) {
        klog("ACPI RSDP: 0x%llx", (unsigned long long)g_bootinfo.rsdp_addr);
    } else {
        klog("ACPI RSDP: not found");
    }
    {
        const AcpiInfo *acpi = acpi_info();
        if (acpi->madt_found) {
            klog("ACPI MADT: 0x%llx, %u CPU(s), %u IOAPIC(s), %u override(s)",
                 (unsigned long long)acpi->madt_addr,
                 (unsigned)acpi->enabled_cpus, (unsigned)acpi->ioapic_count,
                 (unsigned)acpi->override_count);
        } else {
            klog("ACPI MADT: not found");
        }
    }
    klog("PCI DEVICES: %d%s", count, pci_was_truncated() ? " (scan limit reached)" : "");
    for (i = 0; i < count; i++) {
        const PciDevice *dev = pci_device_at(i);
        u32 class_triplet;
        if (dev == (const PciDevice *)0) break;
        class_triplet = ((u32)dev->class_code << 16) |
                        ((u32)dev->subclass << 8) |
                        (u32)dev->prog_if;
        klog("  %02x:%02x.%u vendor=0x%04x device=0x%04x class=0x%06x %s",
             (unsigned)dev->bus, (unsigned)dev->slot, (unsigned)dev->function,
             (unsigned)dev->vendor_id, (unsigned)dev->device_id,
             (unsigned)class_triplet, pci_class_name(dev->class_code, dev->subclass));
    }
}
