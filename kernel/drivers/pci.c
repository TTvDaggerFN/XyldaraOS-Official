/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * Read-only PCI inventory using legacy configuration mechanism #1
 * (I/O ports 0xCF8/0xCFC). This is a discovery foundation for YeeYee AutoPilot:
 * it records bus/slot/function, vendor/device IDs, and class codes for up to
 * PCI_MAX_DEVICES functions. It does not assign resources or drive devices.
 */
#include "kernel.h"
#include "io.h"

#define PCI_CONFIG_ADDRESS 0xCF8u
#define PCI_CONFIG_DATA    0xCFCu
#define PCI_CONFIG_ENABLE  0x80000000u
#define PCI_BUS_COUNT      256u
#define PCI_SLOT_COUNT     32u
#define PCI_FUNC_COUNT     8u

static PciDevice g_pci_devices[PCI_MAX_DEVICES];
static int g_pci_device_count;
static int g_pci_truncated;

static u32 pci_read32(u8 bus, u8 slot, u8 function, u8 offset) {
    u32 address = PCI_CONFIG_ENABLE |
                  ((u32)bus << 16) |
                  ((u32)slot << 11) |
                  ((u32)function << 8) |
                  (u32)(offset & 0xFCu);
    outl(PCI_CONFIG_ADDRESS, address);
    return inl(PCI_CONFIG_DATA);
}

static int pci_id_valid(u32 id) {
    u16 vendor = (u16)(id & 0xFFFFu);
    return vendor != PCI_NO_DEVICE && vendor != 0u;
}

void pci_init(void) {
    u32 bus;
    u32 slot;
    u32 function;
    u32 functions;

    g_pci_device_count = 0;
    g_pci_truncated = 0;

    for (bus = 0u; bus < PCI_BUS_COUNT; bus++) {
        for (slot = 0u; slot < PCI_SLOT_COUNT; slot++) {
            u32 id0 = pci_read32((u8)bus, (u8)slot, 0u, 0x00u);
            u32 header;
            if (!pci_id_valid(id0)) continue;

            functions = 1u;
            header = pci_read32((u8)bus, (u8)slot, 0u, 0x0Cu);
            if (((header >> 16) & 0x80u) != 0u) {
                functions = PCI_FUNC_COUNT;
            }

            for (function = 0u; function < functions; function++) {
                u32 id = (function == 0u) ? id0 : pci_read32((u8)bus, (u8)slot, (u8)function, 0x00u);
                u32 class_reg;
                PciDevice *dev;

                if (!pci_id_valid(id)) continue;
                if (g_pci_device_count >= PCI_MAX_DEVICES) {
                    g_pci_truncated = 1;
                    return;
                }

                class_reg = pci_read32((u8)bus, (u8)slot, (u8)function, 0x08u);
                dev = &g_pci_devices[g_pci_device_count];
                dev->bus = (u8)bus;
                dev->slot = (u8)slot;
                dev->function = (u8)function;
                dev->vendor_id = (u16)(id & 0xFFFFu);
                dev->device_id = (u16)((id >> 16) & 0xFFFFu);
                dev->class_code = (u8)((class_reg >> 24) & 0xFFu);
                dev->subclass = (u8)((class_reg >> 16) & 0xFFu);
                dev->prog_if = (u8)((class_reg >> 8) & 0xFFu);
                g_pci_device_count++;
            }
        }
    }
}

int pci_device_count(void) {
    return g_pci_device_count;
}

int pci_was_truncated(void) {
    return g_pci_truncated;
}

const PciDevice *pci_device_at(int index) {
    if (index < 0 || index >= g_pci_device_count) return (const PciDevice *)0;
    return &g_pci_devices[index];
}

const char *pci_class_name(u8 class_code, u8 subclass) {
    switch (class_code) {
        case 0x01u:
            if (subclass == 0x01u) return "IDE controller";
            if (subclass == 0x06u) return "SATA controller";
            if (subclass == 0x08u) return "NVMe controller";
            return "mass storage controller";
        case 0x02u:
            if (subclass == 0x80u) return "network controller (other)";
            return "network controller";
        case 0x03u:
            return "display controller";
        case 0x04u:
            return "multimedia controller";
        case 0x06u:
            if (subclass == 0x00u) return "host bridge";
            if (subclass == 0x01u) return "ISA bridge";
            if (subclass == 0x04u) return "PCI bridge";
            if (subclass == 0x80u) return "bridge (other)";
            return "bridge";
        case 0x08u:
            return "system peripheral";
        case 0x0Cu:
            if (subclass == 0x03u) return "USB controller";
            if (subclass == 0x05u) return "SMBus controller";
            return "serial bus controller";
        case 0x0Du:
            return "wireless controller";
        default:
            return "other device";
    }
}
