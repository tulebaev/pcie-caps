#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <sys/types.h> // for u_int8_t
#include <sys/mman.h>

typedef u_int8_t u8;

struct pci_dev {
  int domain;			/* PCI domain (host bridge) */
  u8 bus, dev, func;	/* Bus inside domain, device and function */
};

/* file descriptor for /dev/mem */
static int memfd = -1;

int main(void) {
  memfd = open("/dev/mem", O_RDONLY);
  if (memfd < 0) {
    fprintf(stderr, "Can't open /dev/mem: %s\n", strerror(errno));
    return -1;
  }
  struct pci_dev device;
  device.domain = 0;
  device.bus = 0x01;
  device.dev = 0;
  device.func = 0;

  int conf_size = 4096;
  off_t offset = 0xF8000000 + device.bus*0x100000 + device.dev*0x8000 + device.func*0x1000;
  void* mapped_ptr = mmap(0, conf_size, PROT_READ, MAP_SHARED, memfd, offset);
  if (mapped_ptr == MAP_FAILED) {
    fprintf(stderr, "Can't map /dev/mem for device %04x:%02x:%02x.%d, %s",
        device.domain, device.bus, device.dev, device.func, strerror(errno));
    close(memfd);
    return -1;
  }
  for (int i = 0; i < 0x160; ) {
    volatile u8* ptr = (u8*)(mapped_ptr+i);
    printf("%02x ", *ptr);
    i++;
    if ((i % 16) == 0) putchar('\n');
  }
  munmap(mapped_ptr, conf_size);
  close(memfd);
  return 0;
}

