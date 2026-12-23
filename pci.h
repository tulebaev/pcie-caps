#ifndef _PCI_LIB_H
#define _PCI_LIB_H

#include "header.h"

#define UNUSED __attribute__((unused))

//#define PCI_ADDR_IO_MASK (~(pciaddr_t) 0x3)
#define PCI_ADDR_MEM_MASK (~(pciaddr_t) 0xf)
//#define PCI_ADDR_FLAG_MASK 0xf

#define PCI_PRINTF(x,y) __attribute__((format(printf, x, y)))

typedef u_int8_t u8;
typedef u_int16_t u16;
typedef u_int32_t u32;
typedef u_int64_t pciaddr_t;

/*
 *	PCI Access Structure
 */

struct pci_access {
  int debugging;			/* Turn on debugging messages */

  /* Functions you can override: */
  void (*error)(char *msg, ...) PCI_PRINTF(1,2);	/* Write error message and quit */
  void (*warning)(char *msg, ...) PCI_PRINTF(1,2);	/* Write a warning message */
  void (*debug)(char *msg, ...) PCI_PRINTF(1,2);	/* Write a debugging message */

  struct pci_dev *devices;	/* Devices found on this bus */
};

struct pci_access *pci_alloc(void);
void pci_init(struct pci_access *); /* Initialize PCI access */
void pci_cleanup(struct pci_access *);
void pci_scan_bus(struct pci_access *); /* Scanning of devices */

/*
 *	Devices
 */

struct pci_dev {
  struct pci_dev *next;		/* Next device in the chain */
  u16 domain_16;			/* 16-bit version of the PCI domain for backward compatibility */
					/* 0xffff if the real domain doesn't fit in 16 bits */
  u8 bus, dev, func;		/* Bus inside domain, device and function */

  /* These fields are set by pci_fill_info() */
  int known_fields;			/* Set of info fields already known */
  u16 vendor_id, device_id;	/* Identity of the device */
  u16 device_class;			/* PCI device class */
  int irq;			    	/* IRQ number */
  pciaddr_t base_addr[6];	/* Base addresses including flags in lower bits */
  pciaddr_t size[6];		/* Region sizes */
  pciaddr_t rom_base_addr;	/* Expansion ROM base address */
  pciaddr_t rom_size;		/* Expansion ROM size */
  struct pci_cap *first_cap;	/* List of capabilities */
  char *phy_slot;			/* Physical slot */
  char *module_alias;		/* Linux kernel module alias */
  char *label;				/* Device name as exported by BIOS */
  int numa_node;			/* NUMA node */
  pciaddr_t flags[6];		/* PCI_IORESOURCE_* flags for regions */
  pciaddr_t rom_flags;		/* PCI_IORESOURCE_* flags for expansion ROM */
  int domain;				/* PCI domain (host bridge) */

  /* Fields used internally: */
  struct pci_access *access;
  u8 *config;				/* Cached config registers */
  int config_len;
  int hdrtype;				/* Cached low 7 bits of header type, -1 if unknown */
  void *aux;				/* Auxiliary data */
};

int pci_fill_info(struct pci_dev *d, int flags); /* Fill in device information */
int pci_read_block(struct pci_dev *d, int pos, u8 *buf, int len);
void pci_free_dev(struct pci_dev *d);

#define PCI_FILL_IDENT		0x0001
#define PCI_FILL_IRQ		0x0002
#define PCI_FILL_BASES		0x0004
#define PCI_FILL_ROM_BASE	0x0008
#define PCI_FILL_SIZES		0x0010
#define PCI_FILL_CLASS		0x0020
#define PCI_FILL_CAPS		0x0040
#define PCI_FILL_EXT_CAPS	0x0080
#define PCI_FILL_PHYS_SLOT	0x0100
#define PCI_FILL_MODULE_ALIAS	0x0200
#define PCI_FILL_LABEL		0x0400
#define PCI_FILL_NUMA_NODE	0x0800
#define PCI_FILL_IO_FLAGS	0x1000
#define PCI_FILL_RESCAN		0x00010000

/*
 *	Capabilities
 */

struct pci_cap {
  struct pci_cap *next;
  u16 id;				/* PCI_CAP_ID_xxx */
  u16 type;				/* PCI_CAP_xxx */
  unsigned int addr;	/* Position in the config space */
};

#define PCI_CAP_NORMAL		1	/* Traditional PCI capabilities */
#define PCI_CAP_EXTENDED	2	/* PCIe extended capabilities */

struct pci_cap *pci_find_cap(struct pci_dev *d, unsigned int id, unsigned int type);

/*
 *	Filters
 */

struct pci_filter {
  int domain, bus, slot, func;			/* -1 = ANY */
  int vendor, device, device_class;
  int rfu[3];
};

void pci_filter_init(struct pci_filter *);
int pci_filter_match(struct pci_filter *, struct pci_dev *);

#endif
