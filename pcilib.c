#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <sys/io.h>

#include "pci.h"

#define PCI_HAVE_64BIT_ADDRESS

/* BYTE_ORDER == LITTLE_ENDIAN */
#define cpu_to_le16(x) (x)
#define cpu_to_le32(x) (x)
#define le16_to_cpu(x) (x)
#define le32_to_cpu(x) (x)

int pci_generic_fill_info(struct pci_dev *d, int flags);
int pci_generic_block_read(struct pci_dev *, int pos, u8 *buf, int len);
int pci_generic_block_write(struct pci_dev *, int pos, u8 *buf, int len);

static void conf12_init(struct pci_access *);
static void conf12_cleanup(struct pci_access *);
static int conf1_read(struct pci_dev *d, int pos, u8 *buf, int len);
//static int conf1_write(struct pci_dev *d, int pos, u8 *buf, int len);

void *pci_malloc(struct pci_access *a, int size)
{
  void *x = malloc(size);
  if (!x)
    a->error("Out of memory (allocation of %d bytes failed)", size);
  return x;
}

void pci_mfree(void *x)
{
  if (x)
    free(x);
}

static void pci_generic_error(char *msg, ...)
{
  va_list args;
  va_start(args, msg);
  fputs("pcilib: ", stderr);
  vfprintf(stderr, msg, args);
  fputc('\n', stderr);
  exit(1);
}

static void pci_generic_warn(char *msg, ...)
{
  va_list args;
  va_start(args, msg);
  fputs("pcilib: ", stderr);
  vfprintf(stderr, msg, args);
  fputc('\n', stderr);
}

static void pci_generic_debug(char *msg, ...)
{
  va_list args;
  va_start(args, msg);
  vfprintf(stdout, msg, args);
  va_end(args);
}

static void pci_null_debug(char *msg UNUSED, ...)
{
}

struct pci_access *pci_alloc(void)
{
  struct pci_access *a = malloc(sizeof(struct pci_access));
  memset(a, 0, sizeof(*a));
  return a;
}

void pci_init(struct pci_access *a)
{
  if (!a->error)
    a->error = pci_generic_error;
  if (!a->warning)
    a->warning = pci_generic_warn;
  if (!a->debug)
    a->debug = pci_generic_debug;
  if (!a->debugging)
    a->debug = pci_null_debug;

  conf12_init(a); /* i386 ports access method is used */
}

void pci_filter_init(struct pci_filter *f)
{
  f->domain = f->bus = f->slot = f->func = -1;
  f->vendor = f->device = f->device_class = -1;
}

int pci_filter_match(struct pci_filter *f, struct pci_dev *d)
{
  if ((f->domain >= 0 && f->domain != d->domain) ||
      (f->bus >= 0 && f->bus != d->bus) ||
      (f->slot >= 0 && f->slot != d->dev) ||
      (f->func >= 0 && f->func != d->func))
    return 0;
  if (f->device >= 0 || f->vendor >= 0)
  {
    pci_fill_info(d, PCI_FILL_IDENT);
    if ((f->device >= 0 && f->device != d->device_id) ||
        (f->vendor >= 0 && f->vendor != d->vendor_id))
      return 0;
  }
  if (f->device_class >= 0)
  {
    pci_fill_info(d, PCI_FILL_CLASS);
    if (f->device_class != d->device_class)
      return 0;
  }
  return 1;
}

struct pci_dev *pci_alloc_dev(struct pci_access *a)
{
  struct pci_dev *d = pci_malloc(a, sizeof(struct pci_dev));

  memset(d, 0, sizeof(*d));
  d->access = a;
  d->hdrtype = -1;
  d->numa_node = -1;
  return d;
}

int pci_link_dev(struct pci_access *a, struct pci_dev *d)
{
  d->next = a->devices;
  a->devices = d;

  /*
   * Applications compiled with older versions of libpci do not expect
   * 32-bit domain numbers. To keep them working, we keep a 16-bit
   * version of the domain number at the previous location in struct
   * pci_dev. This will keep backward compatibility on systems which
   * don't require large domain numbers.
   */
  if (d->domain > 0xffff)
    d->domain_16 = 0xffff;
  else
    d->domain_16 = d->domain;

  return 1;
}

/* Access to configuration space */

static inline void pci_read_data(struct pci_dev *d, void *buf, int pos, int len)
{
  if (pos & (len-1))
    d->access->error("Unaligned read: pos=%02x, len=%d", pos, len);
  if (pos + len <= d->config_len)
    memcpy(buf, d->config + pos, len);
  else if (!conf1_read(d, pos, buf, len))
    memset(buf, 0xff, len);
}

u8 pci_read_byte(struct pci_dev *d, int pos)
{
  u8 buf;
  pci_read_data(d, &buf, pos, 1);
  return buf;
}

u16 pci_read_word(struct pci_dev *d, int pos)
{
  u16 buf;
  pci_read_data(d, &buf, pos, 2);
  return le16_to_cpu(buf);
}

u32 pci_read_long(struct pci_dev *d, int pos)
{
  u32 buf;
  pci_read_data(d, &buf, pos, 4);
  return le32_to_cpu(buf);
}

int pci_read_block(struct pci_dev *d, int pos, u8 *buf, int len)
{
  return conf1_read(d, pos, buf, len);
}

static void pci_add_cap(struct pci_dev *d, unsigned int addr, unsigned int id, unsigned int type)
{
  struct pci_cap *cap = pci_malloc(d->access, sizeof(*cap));

  cap->next = d->first_cap;
  d->first_cap = cap;
  cap->addr = addr;
  cap->id = id;
  cap->type = type;
  d->access->debug("%04x:%02x:%02x.%d: Found capability %04x of type %d at %04x\n",
    d->domain, d->bus, d->dev, d->func, id, type, addr);
}

static void pci_scan_trad_caps(struct pci_dev *d)
{
  u16 status = pci_read_word(d, PCI_STATUS);
  u8 been_there[256];
  int where;

  if (!(status & PCI_STATUS_CAP_LIST))
    return;

  memset(been_there, 0, 256);
  where = pci_read_byte(d, PCI_CAPABILITY_LIST) & ~3;
  while (where)
  {
    u8 id = pci_read_byte(d, where + PCI_CAP_LIST_ID);
    u8 next = pci_read_byte(d, where + PCI_CAP_LIST_NEXT) & ~3;
    if (been_there[where]++)
      break;
    if (id == 0xff)
      break;
    pci_add_cap(d, where, id, PCI_CAP_NORMAL);
    where = next;
  }
}

static void pci_scan_ext_caps(struct pci_dev *d)
{
  u8 been_there[0x1000];
  int where = 0x100;

  if (!pci_find_cap(d, PCI_CAP_ID_EXP, PCI_CAP_NORMAL))
    return;

  memset(been_there, 0, 0x1000);
  do
  {
    u32 header = pci_read_long(d, where);
    if (!header || header == 0xffffffff)
      break;
    int id = header & 0xffff;
    if (been_there[where]++)
      break;
    pci_add_cap(d, where, id, PCI_CAP_EXTENDED);
    where = (header >> 20) & ~3;
  }
  while (where);
}

void pci_free_caps(struct pci_dev *d)
{
  struct pci_cap *cap;

  while (cap = d->first_cap)
  {
    d->first_cap = cap->next;
    pci_mfree(cap);
  }
}

int pci_fill_info(struct pci_dev *d, int flags)
{
  if (flags & PCI_FILL_RESCAN)
  {
    flags &= ~PCI_FILL_RESCAN;
    d->known_fields = 0;
    pci_free_caps(d);
  }
  if (flags & ~d->known_fields)
    d->known_fields |= pci_generic_fill_info(d, flags & ~d->known_fields);
  return d->known_fields;
}

struct pci_cap *pci_find_cap(struct pci_dev *d, unsigned int id, unsigned int type)
{
  struct pci_cap *c;

  pci_fill_info(d, ((type == PCI_CAP_NORMAL) ? PCI_FILL_CAPS : PCI_FILL_EXT_CAPS));
  for (c = d->first_cap; c; c = c->next)
    if (c->type == type && c->id == id)
      return c;
  return NULL;
}

void pci_free_dev(struct pci_dev *d)
{
  pci_free_caps(d);
  pci_mfree(d->module_alias);
  pci_mfree(d->label);
  pci_mfree(d->phy_slot);
  pci_mfree(d);
}

void pci_cleanup(struct pci_access *a)
{
  struct pci_dev *d, *e;
  for (d = a->devices; d; d = e)
  {
    e = d->next;
    pci_free_dev(d);
  }
  conf12_cleanup(a);
  pci_mfree(a);
}

static inline int intel_setup_io(struct pci_access *a UNUSED)
{
  return (iopl(3) < 0) ? 0 : 1;
}

static inline int intel_cleanup_io(struct pci_access *a UNUSED)
{
  iopl(3);
  return -1;
}

/* Use direct hardware access mechanisms */
static int conf12_io_enabled = -1;    /* -1=haven't tried, 0=failed, 1=succeeded */

static int conf12_setup_io(struct pci_access *a)
{
  if (conf12_io_enabled < 0)
    conf12_io_enabled = intel_setup_io(a);
  return conf12_io_enabled;
}

static void conf12_init(struct pci_access *a)
{
  if (!conf12_setup_io(a))
    a->error("No permission to access I/O ports (you probably have to be root).");
}

static void conf12_cleanup(struct pci_access *a UNUSED)
{
  if (conf12_io_enabled > 0)
    conf12_io_enabled = intel_cleanup_io(a);
}

static int conf1_read(struct pci_dev *d, int pos, u8 *buf, int len)
{
  int addr = 0xcfc + (pos&3);

  if (pos >= 256)
    return 0;

  outl(0x80000000 | ((d->bus & 0xff) << 16) | (PCI_DEVFN(d->dev, d->func) << 8) | (pos&~3), 0xcf8);

  switch (len)
  {
    case 1:
      buf[0] = inb(addr);
      break;
    case 2:
      ((u16*)buf)[0] = cpu_to_le16(inw(addr));
      break;
    case 4:
      ((u32*)buf)[0] = cpu_to_le32(inl(addr));
      break;
    default:
      return pci_generic_block_read(d, pos, buf, len);
  }
  return 1;
}

static int conf1_write(struct pci_dev *d, int pos, u8 *buf, int len)
{
  int addr = 0xcfc + (pos&3);

  if (pos >= 256)
    return 0;

  outl(0x80000000 | ((d->bus & 0xff) << 16) | (PCI_DEVFN(d->dev, d->func) << 8) | (pos&~3), 0xcf8);

  switch (len)
  {
    case 1:
      outb(buf[0], addr);
      break;
    case 2:
      outw(le16_to_cpu(((u16*)buf)[0]), addr);
      break;
    case 4:
      outl(le32_to_cpu(((u32*)buf)[0]), addr);
      break;
    default:
      return pci_generic_block_write(d, pos, buf, len);
  }
  return 1;
}

void pci_generic_scan_bus(struct pci_access *a, u8 *busmap, int bus)
{
  int dev, multi, ht;
  struct pci_dev *t;

  a->debug("Scanning bus %02x for devices...\n", bus);
  if (busmap[bus])
  {
    a->warning("Bus %02x seen twice (firmware bug). Ignored.", bus);
    return;
  }
  busmap[bus] = 1;
  t = pci_alloc_dev(a);
  t->bus = bus;
  for (dev=0; dev<32; dev++)
  {
    t->dev = dev;
    multi = 0;
    for (t->func=0; !t->func || multi && t->func<8; t->func++)
    {
      u32 vd = pci_read_long(t, PCI_VENDOR_ID);
      struct pci_dev *d;

      if (!vd || vd == 0xffffffff)
        continue;
      ht = pci_read_byte(t, PCI_HEADER_TYPE);
      if (!t->func)
        multi = ht & 0x80;
      ht &= 0x7f;
      d = pci_alloc_dev(a);
      d->bus = t->bus;
      d->dev = t->dev;
      d->func = t->func;
      d->vendor_id = vd & 0xffff;
      d->device_id = vd >> 16U;
      d->known_fields = PCI_FILL_IDENT;
      d->hdrtype = ht;
      pci_link_dev(a, d);
      switch (ht)
      {
        case PCI_HEADER_TYPE_NORMAL:
          break;
        case PCI_HEADER_TYPE_BRIDGE:
        case PCI_HEADER_TYPE_CARDBUS:
          pci_generic_scan_bus(a, busmap, pci_read_byte(t, PCI_SECONDARY_BUS));
          break;
        default:
          a->debug("Device %04x:%02x:%02x.%d has unknown header type %02x.\n", d->domain, d->bus, d->dev, d->func, ht);
      }
    }
  }
  pci_free_dev(t);
}

void pci_scan_bus(struct pci_access *a)
{
  u8 busmap[256];

  memset(busmap, 0, sizeof(busmap));
  pci_generic_scan_bus(a, busmap, 0);
}

int pci_generic_fill_info(struct pci_dev *d, int flags)
{
  struct pci_access *a = d->access;

  if ((flags & (PCI_FILL_BASES | PCI_FILL_ROM_BASE)) && d->hdrtype < 0)
       d->hdrtype = pci_read_byte(d, PCI_HEADER_TYPE) & 0x7f;
  if (flags & PCI_FILL_IDENT)
  {
    d->vendor_id = pci_read_word(d, PCI_VENDOR_ID);
    d->device_id = pci_read_word(d, PCI_DEVICE_ID);
  }
  if (flags & PCI_FILL_CLASS)
      d->device_class = pci_read_word(d, PCI_CLASS_DEVICE);
  if (flags & PCI_FILL_IRQ)
    d->irq = pci_read_byte(d, PCI_INTERRUPT_LINE);
  if (flags & PCI_FILL_BASES)
  {
    int cnt = 0, i;
    memset(d->base_addr, 0, sizeof(d->base_addr));
    switch (d->hdrtype)
    {
      case PCI_HEADER_TYPE_NORMAL:
        cnt = 6;
        break;
      case PCI_HEADER_TYPE_BRIDGE:
        cnt = 2;
        break;
      case PCI_HEADER_TYPE_CARDBUS:
        cnt = 1;
        break;
    }
    if (cnt)
    {
      for (i=0; i<cnt; i++)
      {
        u32 x = pci_read_long(d, PCI_BASE_ADDRESS_0 + i*4);
        if (!x || x == (u32) ~0)
          continue;
        if ((x & PCI_BASE_ADDRESS_SPACE) == PCI_BASE_ADDRESS_SPACE_IO)
          d->base_addr[i] = x;
        else
        {
          if ((x & PCI_BASE_ADDRESS_MEM_TYPE_MASK) != PCI_BASE_ADDRESS_MEM_TYPE_64)
            d->base_addr[i] = x;
          else if (i >= cnt-1)
            a->warning("%04x:%02x:%02x.%d: Invalid 64-bit address seen for BAR %d.", d->domain, d->bus, d->dev, d->func, i);
          else
          {
            u32 y = pci_read_long(d, PCI_BASE_ADDRESS_0 + (++i)*4);
#ifdef PCI_HAVE_64BIT_ADDRESS
            d->base_addr[i-1] = x | (((pciaddr_t) y) << 32);
#else
            if (y)
              a->warning("%04x:%02x:%02x.%d 64-bit device address ignored.", d->domain, d->bus, d->dev, d->func);
            else
              d->base_addr[i-1] = x;
#endif
          }
        }
      }
    }
  }
  if (flags & PCI_FILL_ROM_BASE)
  {
    int reg = 0;
    d->rom_base_addr = 0;
    switch (d->hdrtype)
    {
      case PCI_HEADER_TYPE_NORMAL:
        reg = PCI_ROM_ADDRESS;
        break;
      case PCI_HEADER_TYPE_BRIDGE:
        reg = PCI_ROM_ADDRESS1;
        break;
    }
    if (reg)
    {
      u32 u = pci_read_long(d, reg);
      if (u != 0xffffffff)
        d->rom_base_addr = u;
    }
  }
#if 0
  if (flags & (PCI_FILL_CAPS | PCI_FILL_EXT_CAPS))
    flags |= pci_scan_caps(d, flags);
#else
  if (flags & PCI_FILL_EXT_CAPS)
    flags |= PCI_FILL_CAPS;
  if ((flags & PCI_FILL_CAPS) && !(d->known_fields & PCI_FILL_CAPS))
  {
    pci_scan_trad_caps(d);
    d->known_fields |= PCI_FILL_CAPS;
  }
  if ((flags & PCI_FILL_EXT_CAPS) && !(d->known_fields & PCI_FILL_EXT_CAPS))
  {
    pci_scan_ext_caps(d);
    d->known_fields |= PCI_FILL_EXT_CAPS;
  }
#endif

  return flags & ~PCI_FILL_SIZES;
}

static int pci_generic_block_op(struct pci_dev *d, int pos, u8 *buf, int len,
                                int (*r)(struct pci_dev *d, int pos, u8 *buf, int len))
{
  if ((pos & 1) && len >= 1)
  {
    if (!r(d, pos, buf, 1))
      return 0;
    pos++; buf++; len--;
  }
  if ((pos & 3) && len >= 2)
  {
    if (!r(d, pos, buf, 2))
      return 0;
    pos += 2; buf += 2; len -= 2;
  }
  while (len >= 4)
  {
    if (!r(d, pos, buf, 4))
      return 0;
      pos += 4; buf += 4; len -= 4;
  }
  if (len >= 2)
  {
    if (!r(d, pos, buf, 2))
      return 0;
    pos += 2; buf += 2; len -= 2;
  }
  if (len && !r(d, pos, buf, 1))
    return 0;
  return 1;
}

int pci_generic_block_read(struct pci_dev *d, int pos, u8 *buf, int len)
{
  return pci_generic_block_op(d, pos, buf, len, conf1_read);
}

int pci_generic_block_write(struct pci_dev *d, int pos, u8 *buf, int len)
{
  return pci_generic_block_op(d, pos, buf, len, conf1_write);
}
