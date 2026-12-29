#ifndef PCI_H
#define PCI_H
#include "types.h"

#define PCI_MAX_DEVICES 64

typedef struct {
    uint8_t  bus, dev, fn;
    uint8_t  class_code, subclass, prog_if, header_type;
    uint16_t vendor_id, device_id;
    uint32_t bar[6];
} pci_device_t;

void pci_scan(void);
void pci_dump(void);
void pci_match(void);
const char *pci_report(void);
int  pci_count(void);
const pci_device_t *pci_get(int index);
uint32_t pci_read(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off);
void pci_write(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off, uint32_t val);
#endif
