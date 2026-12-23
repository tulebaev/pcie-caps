/* gcc -o pcie-caps pcie-caps.c pcilib.c
   sudo ./pcie-caps */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pci.h"
#include <mcheck.h>

/* Useful macros for decoding of bits and bit fields */
#define FLAG(x,y) ((x & y) ? '+' : '-')
#define BITS(x,at,width) (((x) >> (at)) & ((1 << (width)) - 1))
#define TABLE(tab,x,buf) ((x) < sizeof(tab)/sizeof((tab)[0]) ? (tab)[x] : (sprintf((buf), "??%d", (x)), (buf)))

int verbose;  /* Show detailed information */
struct pci_filter filter; /* Device filter */
int seen_errors = 0;

/*** Config space accesses ***/

static void check_conf_range(struct pci_dev *d, unsigned int pos, unsigned int len)
{
  if ((pos + len) > d->config_len)
    fprintf(stderr, "Internal bug: Accessing non-read configuration byte at position %x", pos);
}

u8 get_conf_byte(struct pci_dev *d, unsigned int pos)
{
  check_conf_range(d, pos, 1);
  return d->config[pos];
}

u16 get_conf_word(struct pci_dev *d, unsigned int pos)
{
  check_conf_range(d, pos, 2);
  return d->config[pos] | (d->config[pos+1] << 8);
}

u32 get_conf_long(struct pci_dev *d, unsigned int pos)
{
  check_conf_range(d, pos, 4);
  return d->config[pos] |
    (d->config[pos+1] << 8) |
    (d->config[pos+2] << 16) |
    (d->config[pos+3] << 24);
}

/* Capabilities output */

static void cap_debug_port(int cap)
{
  int bar = cap >> 13;
  int pos = cap & 0x1fff;
  printf("Debug port: BAR=%d offset=%04x\n", bar, pos);
}

static void cap_af(struct pci_dev *d, int where)
{
  u8 reg;

  printf("PCI Advanced Features\n");
  if (verbose < 2)
    return;

  reg = get_conf_byte(d, where + PCI_AF_CAP);
  printf("\t\tAFCap: TP%c FLR%c\n", FLAG(reg, PCI_AF_CAP_TP),
         FLAG(reg, PCI_AF_CAP_FLR));
  reg = get_conf_byte(d, where + PCI_AF_CTRL);
  printf("\t\tAFCtrl: FLR%c\n", FLAG(reg, PCI_AF_CTRL_FLR));
  reg = get_conf_byte(d, where + PCI_AF_STATUS);
  printf("\t\tAFStatus: TP%c\n", FLAG(reg, PCI_AF_STATUS_TP));
}

static void cap_sata_hba(struct pci_dev *d, int where, int cap)
{
  u32 bars;
  int bar;

  printf("SATA HBA v%d.%d", BITS(cap, 4, 4), BITS(cap, 0, 4));
  if (verbose < 2)
  {
    printf("\n");
    return;
  }

  bars = get_conf_long(d, where + PCI_SATA_HBA_BARS);
  bar = BITS(bars, 0, 4);
  if (bar >= 4 && bar <= 9)
    printf(" BAR%d Offset=%08x\n", bar - 4, BITS(bars, 4, 20));
  else if (bar == 15)
    printf(" InCfgSpace\n");
  else
    printf(" BAR??%d\n", bar);
}

static void cap_pm(struct pci_dev *d, int where, int cap)
{
  int t, b;
  static int pm_aux_current[8] = { 0, 55, 100, 160, 220, 270, 320, 375 };

  printf("Power Management version %d\n", cap & PCI_PM_CAP_VER_MASK);

  if (verbose < 2)
    return;

  printf("\t\tFlags: PMEClk%c DSI%c D1%c D2%c AuxCurrent=%dmA PME(D0%c,D1%c,D2%c,D3hot%c,D3cold%c)\n",
    FLAG(cap, PCI_PM_CAP_PME_CLOCK),
    FLAG(cap, PCI_PM_CAP_DSI),
    FLAG(cap, PCI_PM_CAP_D1),
    FLAG(cap, PCI_PM_CAP_D2),
    pm_aux_current[(cap & PCI_PM_CAP_AUX_C_MASK) >> 6],
    FLAG(cap, PCI_PM_CAP_PME_D0),
    FLAG(cap, PCI_PM_CAP_PME_D1),
    FLAG(cap, PCI_PM_CAP_PME_D2),
    FLAG(cap, PCI_PM_CAP_PME_D3_HOT),
    FLAG(cap, PCI_PM_CAP_PME_D3_COLD));
  t = get_conf_word(d, where + PCI_PM_CTRL);
  printf("\t\tStatus: D%d NoSoftRst%c PME-Enable%c DSel=%d DScale=%d PME%c\n",
    t & PCI_PM_CTRL_STATE_MASK,
    FLAG(t, PCI_PM_CTRL_NO_SOFT_RST),
    FLAG(t, PCI_PM_CTRL_PME_ENABLE),
    (t & PCI_PM_CTRL_DATA_SEL_MASK) >> 9,
    (t & PCI_PM_CTRL_DATA_SCALE_MASK) >> 13,
    FLAG(t, PCI_PM_CTRL_PME_STATUS));
  b = get_conf_byte(d, where + PCI_PM_PPB_EXTENSIONS);
  if (b)
    printf("\t\tBridge: PM%c B3%c\n",
      FLAG(t, PCI_PM_BPCC_ENABLE),
      FLAG(~t, PCI_PM_PPB_B2_B3));
}

static void cap_msi(struct pci_dev *d, int where, int cap)
{
  int is64;
  u32 t;
  u16 w;

  printf("MSI: Enable%c Count=%d/%d Maskable%c 64bit%c\n",
    FLAG(cap, PCI_MSI_FLAGS_ENABLE),
    1 << ((cap & PCI_MSI_FLAGS_QSIZE) >> 4),
    1 << ((cap & PCI_MSI_FLAGS_QMASK) >> 1),
    FLAG(cap, PCI_MSI_FLAGS_MASK_BIT),
    FLAG(cap, PCI_MSI_FLAGS_64BIT));
  if (verbose < 2)
    return;
  is64 = cap & PCI_MSI_FLAGS_64BIT;
  printf("\t\tAddress: ");
  if (is64)
  {
    t = get_conf_long(d, where + PCI_MSI_ADDRESS_HI);
    w = get_conf_word(d, where + PCI_MSI_DATA_64);
    printf("%08x", t);
  }
  else
    w = get_conf_word(d, where + PCI_MSI_DATA_32);
  t = get_conf_long(d, where + PCI_MSI_ADDRESS_LO);
  printf("%08x  Data: %04x\n", t, w);
  if (cap & PCI_MSI_FLAGS_MASK_BIT)
  {
    u32 mask, pending;
    if (is64)
    {
      mask = get_conf_long(d, where + PCI_MSI_MASK_BIT_64);
      pending = get_conf_long(d, where + PCI_MSI_PENDING_64);
    }
    else
    {
      mask = get_conf_long(d, where + PCI_MSI_MASK_BIT_32);
      pending = get_conf_long(d, where + PCI_MSI_PENDING_32);
    }
    printf("\t\tMasking: %08x  Pending: %08x\n", mask, pending);
  }
}

static void cap_ssvid(struct pci_dev *d, int where)
{
  u16 subsys_v = get_conf_word(d, where + PCI_SSVID_VENDOR);
  u16 subsys_d = get_conf_word(d, where + PCI_SSVID_DEVICE);
  printf("Subsystem: [%04x:%04x]\n", subsys_v, subsys_d);
}

static void format_agp_rate(int rate, char *buf, int agp3)
{
  char *c = buf;
  int i;

  for (i=0; i<=2; i++)
    if (rate & (1 << i))
    {
      if (c != buf)
        *c++ = ',';
      c += sprintf(c, "x%d", 1 << (i + 2*agp3));
    }
  if (c != buf)
    *c = 0;
  else
    strcpy(buf, "<none>");
}

static void cap_agp(struct pci_dev *d, int where, int cap)
{
  u32 t;
  char rate[16];
  int ver, rev;
  int agp3 = 0;

  ver = (cap >> 4) & 0x0f;
  rev = cap & 0x0f;
  printf("AGP version %x.%x\n", ver, rev);

  if (verbose < 2)
    return;

  t = get_conf_long(d, where + PCI_AGP_STATUS);
  if (ver >= 3 && (t & PCI_AGP_STATUS_AGP3))
    agp3 = 1;
  format_agp_rate(t & 7, rate, agp3);
  printf("\t\tStatus: RQ=%d Iso%c ArqSz=%d Cal=%d SBA%c ITACoh%c GART64%c HTrans%c 64bit%c FW%c AGP3%c Rate=%s\n",
         ((t & PCI_AGP_STATUS_RQ_MASK) >> 24U) + 1,
         FLAG(t, PCI_AGP_STATUS_ISOCH),
         ((t & PCI_AGP_STATUS_ARQSZ_MASK) >> 13),
         ((t & PCI_AGP_STATUS_CAL_MASK) >> 10),
         FLAG(t, PCI_AGP_STATUS_SBA),
         FLAG(t, PCI_AGP_STATUS_ITA_COH),
         FLAG(t, PCI_AGP_STATUS_GART64),
         FLAG(t, PCI_AGP_STATUS_HTRANS),
         FLAG(t, PCI_AGP_STATUS_64BIT),
         FLAG(t, PCI_AGP_STATUS_FW),
         FLAG(t, PCI_AGP_STATUS_AGP3),
         rate);
  t = get_conf_long(d, where + PCI_AGP_COMMAND);
  format_agp_rate(t & 7, rate, agp3);
  printf("\t\tCommand: RQ=%d ArqSz=%d Cal=%d SBA%c AGP%c GART64%c 64bit%c FW%c Rate=%s\n",
         ((t & PCI_AGP_COMMAND_RQ_MASK) >> 24U) + 1,
         ((t & PCI_AGP_COMMAND_ARQSZ_MASK) >> 13),
         ((t & PCI_AGP_COMMAND_CAL_MASK) >> 10),
         FLAG(t, PCI_AGP_COMMAND_SBA),
         FLAG(t, PCI_AGP_COMMAND_AGP),
         FLAG(t, PCI_AGP_COMMAND_GART64),
         FLAG(t, PCI_AGP_COMMAND_64BIT),
         FLAG(t, PCI_AGP_COMMAND_FW),
         rate);
}

static void cap_pcix_nobridge(struct pci_dev *d, int where)
{
  u16 command;
  u32 status;
  static const u8 max_outstanding[8] = { 1, 2, 3, 4, 8, 12, 16, 32 };

  printf("PCI-X non-bridge device\n");

  if (verbose < 2)
    return;

  command = get_conf_word(d, where + PCI_PCIX_COMMAND);
  status = get_conf_long(d, where + PCI_PCIX_STATUS);
  printf("\t\tCommand: DPERE%c ERO%c RBC=%d OST=%d\n",
         FLAG(command, PCI_PCIX_COMMAND_DPERE),
         FLAG(command, PCI_PCIX_COMMAND_ERO),
         1 << (9 + ((command & PCI_PCIX_COMMAND_MAX_MEM_READ_BYTE_COUNT) >> 2U)),
         max_outstanding[(command & PCI_PCIX_COMMAND_MAX_OUTSTANDING_SPLIT_TRANS) >> 4U]);
  printf("\t\tStatus: Dev=%02x:%02x.%d 64bit%c 133MHz%c SCD%c USC%c DC=%s DMMRBC=%u DMOST=%u DMCRS=%u RSCEM%c 266MHz%c 533MHz%c\n",
         (status & PCI_PCIX_STATUS_BUS) >> 8,
         (status & PCI_PCIX_STATUS_DEVICE) >> 3,
         (status & PCI_PCIX_STATUS_FUNCTION),
         FLAG(status, PCI_PCIX_STATUS_64BIT),
         FLAG(status, PCI_PCIX_STATUS_133MHZ),
         FLAG(status, PCI_PCIX_STATUS_SC_DISCARDED),
         FLAG(status, PCI_PCIX_STATUS_UNEXPECTED_SC),
         ((status & PCI_PCIX_STATUS_DEVICE_COMPLEXITY) ? "bridge" : "simple"),
         1 << (9 + ((status & PCI_PCIX_STATUS_DESIGNED_MAX_MEM_READ_BYTE_COUNT) >> 21)),
         max_outstanding[(status & PCI_PCIX_STATUS_DESIGNED_MAX_OUTSTANDING_SPLIT_TRANS) >> 23],
         1 << (3 + ((status & PCI_PCIX_STATUS_DESIGNED_MAX_CUMULATIVE_READ_SIZE) >> 26)),
         FLAG(status, PCI_PCIX_STATUS_RCVD_SC_ERR_MESS),
         FLAG(status, PCI_PCIX_STATUS_266MHZ),
         FLAG(status, PCI_PCIX_STATUS_533MHZ));
}

static void cap_pcix_bridge(struct pci_dev *d, int where)
{
  static const char * const sec_clock_freq[8] = { "conv", "66MHz", "100MHz", "133MHz", "?4", "?5", "?6", "?7" };
  u16 secstatus;
  u32 status, upstcr, downstcr;

  printf("PCI-X bridge device\n");

  if (verbose < 2)
    return;

  secstatus = get_conf_word(d, where + PCI_PCIX_BRIDGE_SEC_STATUS);
  printf("\t\tSecondary Status: 64bit%c 133MHz%c SCD%c USC%c SCO%c SRD%c Freq=%s\n",
         FLAG(secstatus, PCI_PCIX_BRIDGE_SEC_STATUS_64BIT),
         FLAG(secstatus, PCI_PCIX_BRIDGE_SEC_STATUS_133MHZ),
         FLAG(secstatus, PCI_PCIX_BRIDGE_SEC_STATUS_SC_DISCARDED),
         FLAG(secstatus, PCI_PCIX_BRIDGE_SEC_STATUS_UNEXPECTED_SC),
         FLAG(secstatus, PCI_PCIX_BRIDGE_SEC_STATUS_SC_OVERRUN),
         FLAG(secstatus, PCI_PCIX_BRIDGE_SEC_STATUS_SPLIT_REQUEST_DELAYED),
         sec_clock_freq[(secstatus & PCI_PCIX_BRIDGE_SEC_STATUS_CLOCK_FREQ) >> 6]);
  status = get_conf_long(d, where + PCI_PCIX_BRIDGE_STATUS);
  printf("\t\tStatus: Dev=%02x:%02x.%d 64bit%c 133MHz%c SCD%c USC%c SCO%c SRD%c\n",
         (status & PCI_PCIX_BRIDGE_STATUS_BUS) >> 8,
         (status & PCI_PCIX_BRIDGE_STATUS_DEVICE) >> 3,
         (status & PCI_PCIX_BRIDGE_STATUS_FUNCTION),
         FLAG(status, PCI_PCIX_BRIDGE_STATUS_64BIT),
         FLAG(status, PCI_PCIX_BRIDGE_STATUS_133MHZ),
         FLAG(status, PCI_PCIX_BRIDGE_STATUS_SC_DISCARDED),
         FLAG(status, PCI_PCIX_BRIDGE_STATUS_UNEXPECTED_SC),
         FLAG(status, PCI_PCIX_BRIDGE_STATUS_SC_OVERRUN),
         FLAG(status, PCI_PCIX_BRIDGE_STATUS_SPLIT_REQUEST_DELAYED));
  upstcr = get_conf_long(d, where + PCI_PCIX_BRIDGE_UPSTREAM_SPLIT_TRANS_CTRL);
  printf("\t\tUpstream: Capacity=%u CommitmentLimit=%u\n",
         (upstcr & PCI_PCIX_BRIDGE_STR_CAPACITY),
         (upstcr >> 16) & 0xffff);
  downstcr = get_conf_long(d, where + PCI_PCIX_BRIDGE_DOWNSTREAM_SPLIT_TRANS_CTRL);
  printf("\t\tDownstream: Capacity=%u CommitmentLimit=%u\n",
         (downstcr & PCI_PCIX_BRIDGE_STR_CAPACITY),
         (downstcr >> 16) & 0xffff);
}

static void cap_pcix(struct pci_dev *d, int where)
{
  switch (get_conf_byte(d, PCI_HEADER_TYPE) & 0x7f)
  {
    case PCI_HEADER_TYPE_NORMAL:
      cap_pcix_nobridge(d, where);
      break;
    case PCI_HEADER_TYPE_BRIDGE:
      cap_pcix_bridge(d, where);
      break;
  }
}

void show_vendor_caps(struct pci_dev *d, int where, int cap)
{
  printf("Vendor Specific Information: ");
  printf("VendorID=%04x ", get_conf_word(d, PCI_VENDOR_ID));
  printf("Len=%02x\n", BITS(cap, 0, 8));
}

static const char *indicator(int code)
{
  static const char *names[] = { "Unknown", "On", "Blink", "Off" };
  return names[code];
}

static float power_limit(int value, int scale)
{
  static const float scales[4] = { 1.0, 0.1, 0.01, 0.001 };
  return value * scales[scale];
}

static const char *latency_l0s(int value)
{
  static const char *latencies[] = { "<64ns", "<128ns", "<256ns", "<512ns", "<1us", "<2us", "<4us", "unlimited" };
  return latencies[value];
}

static const char *latency_l1(int value)
{
  static const char *latencies[] = { "<1us", "<2us", "<4us", "<8us", "<16us", "<32us", "<64us", "unlimited" };
  return latencies[value];
}

static char *link_speed(int speed)
{
  switch (speed)
  {
    case 1:
      return "2.5GT/s";
    case 2:
      return "5GT/s";
    case 3:
      return "8GT/s";
    case 4:
      return "16GT/s";
    default:
      return "unknown";
  }
}

static const char *aspm_enabled(int code)
{
  static const char *desc[] = { "Disabled", "L0s Enabled", "L1 Enabled", "L0s L1 Enabled" };
  return desc[code];
}

static char *aspm_support(int code)
{
  switch (code)
  {
    case 0:
      return "not supported";
    case 1:
      return "L0s";
    case 2:
      return "L1";
    case 3:
      return "L0s L1";
    default:
      return "unknown";
  }
}

static int device_has_memory_space_bar(struct pci_dev *p)
{
  int i, found = 0;

  for (i=0; i<6; i++)
    if (p->base_addr[i] && p->size[i])
    {
      if (!(p->base_addr[i] & PCI_BASE_ADDRESS_SPACE_IO))
      {
        found = 1;
        break;
      }
    }
  return found;
}

static void cap_express_dev(struct pci_dev *d, int where, int type)
{
  u32 t;
  u16 w;

  t = get_conf_long(d, where + PCI_EXP_DEVCAP);
  printf("\t\tDevCap:\tMaxPayload %d bytes, PhantFunc %d",
    128 << (t & PCI_EXP_DEVCAP_PAYLOAD),
    (1 << ((t & PCI_EXP_DEVCAP_PHANTOM) >> 3)) - 1);
  if ((type == PCI_EXP_TYPE_ENDPOINT) || (type == PCI_EXP_TYPE_LEG_END))
    printf(", Latency L0s %s, L1 %s",
      latency_l0s((t & PCI_EXP_DEVCAP_L0S) >> 6),
      latency_l1((t & PCI_EXP_DEVCAP_L1) >> 9));
  printf("\n");
  printf("\t\t\tExtTag%c", FLAG(t, PCI_EXP_DEVCAP_EXT_TAG));
  if ((type == PCI_EXP_TYPE_ENDPOINT) || (type == PCI_EXP_TYPE_LEG_END) ||
      (type == PCI_EXP_TYPE_UPSTREAM) || (type == PCI_EXP_TYPE_PCI_BRIDGE))
    printf(" AttnBtn%c AttnInd%c PwrInd%c",
      FLAG(t, PCI_EXP_DEVCAP_ATN_BUT),
      FLAG(t, PCI_EXP_DEVCAP_ATN_IND), FLAG(t, PCI_EXP_DEVCAP_PWR_IND));
  printf(" RBE%c",
    FLAG(t, PCI_EXP_DEVCAP_RBE));
  if ((type == PCI_EXP_TYPE_ENDPOINT) || (type == PCI_EXP_TYPE_LEG_END))
    printf(" FLReset%c", FLAG(t, PCI_EXP_DEVCAP_FLRESET));
  if ((type == PCI_EXP_TYPE_ENDPOINT) || (type == PCI_EXP_TYPE_UPSTREAM) ||
      (type == PCI_EXP_TYPE_PCI_BRIDGE))
    printf(" SlotPowerLimit %.3fW",
      power_limit((t & PCI_EXP_DEVCAP_PWR_VAL) >> 18, (t & PCI_EXP_DEVCAP_PWR_SCL) >> 26));
  printf("\n");

  w = get_conf_word(d, where + PCI_EXP_DEVCTL);
  printf("\t\tDevCtl:\tReport errors: Correctable%c Non-Fatal%c Fatal%c Unsupported%c\n",
    FLAG(w, PCI_EXP_DEVCTL_CERE),
    FLAG(w, PCI_EXP_DEVCTL_NFERE),
    FLAG(w, PCI_EXP_DEVCTL_FERE),
    FLAG(w, PCI_EXP_DEVCTL_URRE));
  printf("\t\t\tRlxdOrd%c ExtTag%c PhantFunc%c AuxPwr%c NoSnoop%c",
    FLAG(w, PCI_EXP_DEVCTL_RELAXED),
    FLAG(w, PCI_EXP_DEVCTL_EXT_TAG),
    FLAG(w, PCI_EXP_DEVCTL_PHANTOM),
    FLAG(w, PCI_EXP_DEVCTL_AUX_PME),
    FLAG(w, PCI_EXP_DEVCTL_NOSNOOP));
  if (type == PCI_EXP_TYPE_PCI_BRIDGE)
    printf(" BrConfRtry%c", FLAG(w, PCI_EXP_DEVCTL_BCRE));
  if (((type == PCI_EXP_TYPE_ENDPOINT) || (type == PCI_EXP_TYPE_LEG_END)) &&
      (t & PCI_EXP_DEVCAP_FLRESET))
    printf(" FLReset%c", FLAG(w, PCI_EXP_DEVCTL_FLRESET));
  printf("\n\t\t\tMaxPayload %d bytes, MaxReadReq %d bytes\n",
    128 << ((w & PCI_EXP_DEVCTL_PAYLOAD) >> 5),
    128 << ((w & PCI_EXP_DEVCTL_READRQ) >> 12));

  w = get_conf_word(d, where + PCI_EXP_DEVSTA);
  printf("\t\tDevSta:\tCorrErr%c UncorrErr%c FatalErr%c UnsuppReq%c AuxPwr%c TransPend%c\n",
    FLAG(w, PCI_EXP_DEVSTA_CED),
    FLAG(w, PCI_EXP_DEVSTA_NFED),
    FLAG(w, PCI_EXP_DEVSTA_FED),
    FLAG(w, PCI_EXP_DEVSTA_URD),
    FLAG(w, PCI_EXP_DEVSTA_AUXPD),
    FLAG(w, PCI_EXP_DEVSTA_TRPND));
}

static void cap_express_link(struct pci_dev *d, int where, int type)
{
  u32 t, aspm;
  u16 w;

  t = get_conf_long(d, where + PCI_EXP_LNKCAP);
  aspm = (t & PCI_EXP_LNKCAP_ASPM) >> 10;
  printf("\t\tLnkCap:\tPort #%d, Speed %s, Width x%d, ASPM %s",
    t >> 24,
    link_speed(t & PCI_EXP_LNKCAP_SPEED), (t & PCI_EXP_LNKCAP_WIDTH) >> 4,
    aspm_support(aspm));
  if (aspm)
  {
    printf(", Exit Latency ");
    if (aspm & 1)
      printf("L0s %s", latency_l0s((t & PCI_EXP_LNKCAP_L0S) >> 12));
    if (aspm & 2)
      printf("%sL1 %s", (aspm & 1) ? ", " : "", latency_l1((t & PCI_EXP_LNKCAP_L1) >> 15));
    }
  printf("\n");
  printf("\t\t\tClockPM%c Surprise%c LLActRep%c BwNot%c ASPMOptComp%c\n",
    FLAG(t, PCI_EXP_LNKCAP_CLOCKPM),
    FLAG(t, PCI_EXP_LNKCAP_SURPRISE),
    FLAG(t, PCI_EXP_LNKCAP_DLLA),
    FLAG(t, PCI_EXP_LNKCAP_LBNC),
    FLAG(t, PCI_EXP_LNKCAP_AOC));

  w = get_conf_word(d, where + PCI_EXP_LNKCTL);
  printf("\t\tLnkCtl:\tASPM %s;", aspm_enabled(w & PCI_EXP_LNKCTL_ASPM));
  if ((type == PCI_EXP_TYPE_ROOT_PORT) || (type == PCI_EXP_TYPE_ENDPOINT) ||
      (type == PCI_EXP_TYPE_LEG_END) || (type == PCI_EXP_TYPE_PCI_BRIDGE))
    printf(" RCB %d bytes", w & PCI_EXP_LNKCTL_RCB ? 128 : 64);
  printf(" Disabled%c CommClk%c\n\t\t\tExtSynch%c ClockPM%c AutWidDis%c BWInt%c AutBWInt%c\n",
    FLAG(w, PCI_EXP_LNKCTL_DISABLE),
    FLAG(w, PCI_EXP_LNKCTL_CLOCK),
    FLAG(w, PCI_EXP_LNKCTL_XSYNCH),
    FLAG(w, PCI_EXP_LNKCTL_CLOCKPM),
    FLAG(w, PCI_EXP_LNKCTL_HWAUTWD),
    FLAG(w, PCI_EXP_LNKCTL_BWMIE),
    FLAG(w, PCI_EXP_LNKCTL_AUTBWIE));

  w = get_conf_word(d, where + PCI_EXP_LNKSTA);
  printf("\t\tLnkSta:\tSpeed %s, Width x%d, TrErr%c Train%c SlotClk%c DLActive%c BWMgmt%c ABWMgmt%c\n",
    link_speed(w & PCI_EXP_LNKSTA_SPEED),
    (w & PCI_EXP_LNKSTA_WIDTH) >> 4,
    FLAG(w, PCI_EXP_LNKSTA_TR_ERR),
    FLAG(w, PCI_EXP_LNKSTA_TRAIN),
    FLAG(w, PCI_EXP_LNKSTA_SL_CLK),
    FLAG(w, PCI_EXP_LNKSTA_DL_ACT),
    FLAG(w, PCI_EXP_LNKSTA_BWMGMT),
    FLAG(w, PCI_EXP_LNKSTA_AUTBW));
}

static void cap_express_slot(struct pci_dev *d, int where)
{
  u32 t;
  u16 w;

  t = get_conf_long(d, where + PCI_EXP_SLTCAP);
  printf("\t\tSltCap:\tAttnBtn%c PwrCtrl%c MRL%c AttnInd%c PwrInd%c HotPlug%c Surprise%c\n",
    FLAG(t, PCI_EXP_SLTCAP_ATNB),
    FLAG(t, PCI_EXP_SLTCAP_PWRC),
    FLAG(t, PCI_EXP_SLTCAP_MRL),
    FLAG(t, PCI_EXP_SLTCAP_ATNI),
    FLAG(t, PCI_EXP_SLTCAP_PWRI),
    FLAG(t, PCI_EXP_SLTCAP_HPC),
    FLAG(t, PCI_EXP_SLTCAP_HPS));
  printf("\t\t\tSlot #%d, PowerLimit %.3fW; Interlock%c NoCompl%c\n",
    (t & PCI_EXP_SLTCAP_PSN) >> 19,
    power_limit((t & PCI_EXP_SLTCAP_PWR_VAL) >> 7, (t & PCI_EXP_SLTCAP_PWR_SCL) >> 15),
    FLAG(t, PCI_EXP_SLTCAP_INTERLOCK),
    FLAG(t, PCI_EXP_SLTCAP_NOCMDCOMP));

  w = get_conf_word(d, where + PCI_EXP_SLTCTL);
  printf("\t\tSltCtl:\tEnable: AttnBtn%c PwrFlt%c MRL%c PresDet%c CmdCplt%c HPIrq%c LinkChg%c\n",
    FLAG(w, PCI_EXP_SLTCTL_ATNB),
    FLAG(w, PCI_EXP_SLTCTL_PWRF),
    FLAG(w, PCI_EXP_SLTCTL_MRLS),
    FLAG(w, PCI_EXP_SLTCTL_PRSD),
    FLAG(w, PCI_EXP_SLTCTL_CMDC),
    FLAG(w, PCI_EXP_SLTCTL_HPIE),
    FLAG(w, PCI_EXP_SLTCTL_LLCHG));
  printf("\t\t\tControl: AttnInd %s, PwrInd %s, Power%c Interlock%c\n",
    indicator((w & PCI_EXP_SLTCTL_ATNI) >> 6),
    indicator((w & PCI_EXP_SLTCTL_PWRI) >> 8),
    FLAG(w, PCI_EXP_SLTCTL_PWRC),
    FLAG(w, PCI_EXP_SLTCTL_INTERLOCK));

  w = get_conf_word(d, where + PCI_EXP_SLTSTA);
  printf("\t\tSltSta:\tStatus: AttnBtn%c PowerFlt%c MRL%c CmdCplt%c PresDet%c Interlock%c\n",
    FLAG(w, PCI_EXP_SLTSTA_ATNB),
    FLAG(w, PCI_EXP_SLTSTA_PWRF),
    FLAG(w, PCI_EXP_SLTSTA_MRL_ST),
    FLAG(w, PCI_EXP_SLTSTA_CMDC),
    FLAG(w, PCI_EXP_SLTSTA_PRES),
    FLAG(w, PCI_EXP_SLTSTA_INTERLOCK));
  printf("\t\t\tChanged: MRL%c PresDet%c LinkState%c\n",
    FLAG(w, PCI_EXP_SLTSTA_MRLS),
    FLAG(w, PCI_EXP_SLTSTA_PRSD),
    FLAG(w, PCI_EXP_SLTSTA_LLCHG));
}

static void cap_express_root(struct pci_dev *d, int where)
{
  u32 w = get_conf_word(d, where + PCI_EXP_RTCTL);
  printf("\t\tRootCtl: ErrCorrectable%c ErrNon-Fatal%c ErrFatal%c PMEIntEna%c CRSVisible%c\n",
    FLAG(w, PCI_EXP_RTCTL_SECEE),
    FLAG(w, PCI_EXP_RTCTL_SENFEE),
    FLAG(w, PCI_EXP_RTCTL_SEFEE),
    FLAG(w, PCI_EXP_RTCTL_PMEIE),
    FLAG(w, PCI_EXP_RTCTL_CRSVIS));

  w = get_conf_word(d, where + PCI_EXP_RTCAP);
  printf("\t\tRootCap: CRSVisible%c\n",
    FLAG(w, PCI_EXP_RTCAP_CRSVIS));

  w = get_conf_long(d, where + PCI_EXP_RTSTA);
  printf("\t\tRootSta: PME ReqID %04x, PMEStatus%c PMEPending%c\n",
    w & PCI_EXP_RTSTA_PME_REQID,
    FLAG(w, PCI_EXP_RTSTA_PME_STATUS),
    FLAG(w, PCI_EXP_RTSTA_PME_PENDING));
}

static const char *cap_express_dev2_timeout_range(int type)
{
  /* Decode Completion Timeout Ranges */
  switch (type)
  {
    case 0:
      return "Not Supported";
    case 1:
      return "Range A";
    case 2:
      return "Range B";
    case 3:
      return "Range AB";
    case 6:
      return "Range BC";
    case 7:
      return "Range ABC";
    case 14:
      return "Range BCD";
    case 15:
      return "Range ABCD";
    default:
      return "Unknown";
  }
}

static const char *cap_express_dev2_timeout_value(int type)
{
  /* Decode Completion Timeout Value */
  switch (type)
  {
    case 0:
      return "50us to 50ms";
    case 1:
      return "50us to 100us";
    case 2:
      return "1ms to 10ms";
    case 5:
      return "16ms to 55ms";
    case 6:
      return "65ms to 210ms";
    case 9:
      return "260ms to 900ms";
    case 10:
      return "1s to 3.5s";
    case 13:
      return "4s to 13s";
    case 14:
      return "17s to 64s";
    default:
      return "Unknown";
  }
}

static const char *cap_express_devcap2_obff(int obff)
{
  switch (obff)
  {
    case 1:
      return "Via message";
    case 2:
      return "Via WAKE#";
    case 3:
      return "Via message/WAKE#";
    default:
      return "Not Supported";
  }
}

static const char *cap_express_devctl2_obff(int obff)
{
  switch (obff)
  {
    case 0:
      return "Disabled";
    case 1:
      return "Via message A";
    case 2:
      return "Via message B";
    case 3:
      return "Via WAKE#";
    default:
      return "Unknown";
  }
}

static void cap_express_dev2(struct pci_dev *d, int where, int type)
{
  u32 l;
  u16 w;
  int has_mem_bar = device_has_memory_space_bar(d);

  l = get_conf_long(d, where + PCI_EXP_DEVCAP2);
  printf("\t\tDevCap2: Completion Timeout: %s, TimeoutDis%c, LTR%c, OBFF %s",
    cap_express_dev2_timeout_range(PCI_EXP_DEV2_TIMEOUT_RANGE(l)),
    FLAG(l, PCI_EXP_DEV2_TIMEOUT_DIS),
    FLAG(l, PCI_EXP_DEVCAP2_LTR),
    cap_express_devcap2_obff(PCI_EXP_DEVCAP2_OBFF(l)));
  if (type == PCI_EXP_TYPE_ROOT_PORT || type == PCI_EXP_TYPE_DOWNSTREAM)
    printf(" ARIFwd%c\n", FLAG(l, PCI_EXP_DEV2_ARI));
  else
    printf("\n");
  if (type == PCI_EXP_TYPE_ROOT_PORT || type == PCI_EXP_TYPE_UPSTREAM ||
      type == PCI_EXP_TYPE_DOWNSTREAM || has_mem_bar)
  {
    printf("\t\t\t AtomicOpsCap:");
    if (type == PCI_EXP_TYPE_ROOT_PORT || type == PCI_EXP_TYPE_UPSTREAM ||
        type == PCI_EXP_TYPE_DOWNSTREAM)
      printf(" Routing%c", FLAG(l, PCI_EXP_DEVCAP2_ATOMICOP_ROUTING));
    if (type == PCI_EXP_TYPE_ROOT_PORT || has_mem_bar)
      printf(" 32bit%c 64bit%c 128bitCAS%c",
        FLAG(l, PCI_EXP_DEVCAP2_32BIT_ATOMICOP_COMP),
        FLAG(l, PCI_EXP_DEVCAP2_64BIT_ATOMICOP_COMP),
        FLAG(l, PCI_EXP_DEVCAP2_128BIT_CAS_COMP));
    printf("\n");
  }

  w = get_conf_word(d, where + PCI_EXP_DEVCTL2);
  printf("\t\tDevCtl2: Completion Timeout: %s, TimeoutDis%c, LTR%c, OBFF %s",
    cap_express_dev2_timeout_value(PCI_EXP_DEV2_TIMEOUT_VALUE(w)),
    FLAG(w, PCI_EXP_DEV2_TIMEOUT_DIS),
    FLAG(w, PCI_EXP_DEV2_LTR),
    cap_express_devctl2_obff(PCI_EXP_DEV2_OBFF(w)));
  if (type == PCI_EXP_TYPE_ROOT_PORT || type == PCI_EXP_TYPE_DOWNSTREAM)
    printf(" ARIFwd%c\n", FLAG(w, PCI_EXP_DEV2_ARI));
  else
    printf("\n");
  if (type == PCI_EXP_TYPE_ROOT_PORT || type == PCI_EXP_TYPE_UPSTREAM ||
      type == PCI_EXP_TYPE_DOWNSTREAM || type == PCI_EXP_TYPE_ENDPOINT ||
      type == PCI_EXP_TYPE_ROOT_INT_EP || type == PCI_EXP_TYPE_LEG_END)
  {
    printf("\t\t\t AtomicOpsCtl:");
    if (type == PCI_EXP_TYPE_ROOT_PORT || type == PCI_EXP_TYPE_ENDPOINT ||
        type == PCI_EXP_TYPE_ROOT_INT_EP || type == PCI_EXP_TYPE_LEG_END)
      printf(" ReqEn%c", FLAG(w, PCI_EXP_DEV2_ATOMICOP_REQUESTER_EN));
    if (type == PCI_EXP_TYPE_ROOT_PORT || type == PCI_EXP_TYPE_UPSTREAM ||
        type == PCI_EXP_TYPE_DOWNSTREAM)
      printf(" EgressBlck%c", FLAG(w, PCI_EXP_DEV2_ATOMICOP_EGRESS_BLOCK));
    printf("\n");
  }
}

static const char *cap_express_link2_speed(int type)
{
  switch (type)
  {
    case 0: /* hardwire to 0 means only the 2.5GT/s is supported */
    case 1:
      return "2.5GT/s";
    case 2:
      return "5GT/s";
    case 3:
      return "8GT/s";
    case 4:
      return "16GT/s";
    default:
      return "Unknown";
  }
}

static const char *cap_express_link2_deemphasis(int type)
{
  switch (type)
  {
    case 0:
      return "-6dB";
    case 1:
      return "-3.5dB";
    default:
      return "Unknown";
  }
}

static const char *cap_express_link2_transmargin(int type)
{
  switch (type)
  {
    case 0:
      return "Normal Operating Range";
    case 1:
      return "800-1200mV(full-swing)/400-700mV(half-swing)";
    case 2:
    case 3:
    case 4:
    case 5:
      return "200-400mV(full-swing)/100-200mV(half-swing)";
    default:
      return "Unknown";
  }
}

static void cap_express_link2(struct pci_dev *d, int where, int type)
{
  u16 w;

  if (!((type == PCI_EXP_TYPE_ENDPOINT || type == PCI_EXP_TYPE_LEG_END) &&
        (d->dev != 0 || d->func != 0)))
  {
    w = get_conf_word(d, where + PCI_EXP_LNKCTL2);
    printf("\t\tLnkCtl2: Target Link Speed: %s, EnterCompliance%c SpeedDis%c",
      cap_express_link2_speed(PCI_EXP_LNKCTL2_SPEED(w)),
      FLAG(w, PCI_EXP_LNKCTL2_CMPLNC),
      FLAG(w, PCI_EXP_LNKCTL2_SPEED_DIS));
    if (type == PCI_EXP_TYPE_DOWNSTREAM)
      printf(", Selectable De-emphasis: %s",
    cap_express_link2_deemphasis(PCI_EXP_LNKCTL2_DEEMPHASIS(w)));
    printf("\n"
      "\t\t\t Transmit Margin: %s, EnterModifiedCompliance%c ComplianceSOS%c\n"
      "\t\t\t Compliance De-emphasis: %s\n",
      cap_express_link2_transmargin(PCI_EXP_LNKCTL2_MARGIN(w)),
      FLAG(w, PCI_EXP_LNKCTL2_MOD_CMPLNC),
      FLAG(w, PCI_EXP_LNKCTL2_CMPLNC_SOS),
      cap_express_link2_deemphasis(PCI_EXP_LNKCTL2_COM_DEEMPHASIS(w)));
  }

  w = get_conf_word(d, where + PCI_EXP_LNKSTA2);
  printf("\t\tLnkSta2: Current De-emphasis Level: %s, EqualizationComplete%c, EqualizationPhase1%c\n"
    "\t\t\t EqualizationPhase2%c, EqualizationPhase3%c, LinkEqualizationRequest%c\n",
    cap_express_link2_deemphasis(PCI_EXP_LINKSTA2_DEEMPHASIS(w)),
    FLAG(w, PCI_EXP_LINKSTA2_EQU_COMP),
    FLAG(w, PCI_EXP_LINKSTA2_EQU_PHASE1),
    FLAG(w, PCI_EXP_LINKSTA2_EQU_PHASE2),
    FLAG(w, PCI_EXP_LINKSTA2_EQU_PHASE3),
    FLAG(w, PCI_EXP_LINKSTA2_EQU_REQ));
}

static void cap_express_slot2(struct pci_dev *d UNUSED, int where UNUSED)
{
  /* No capabilities that require this field in PCIe rev2.0 spec. */
}

static int cap_express(struct pci_dev *d, int where, int cap)
{
  int type = (cap & PCI_EXP_FLAGS_TYPE) >> 4;
  int size;
  int slot = 0;
  int link = 1;

  printf("Express ");
  if (verbose >= 2)
    printf("(v%d) ", cap & PCI_EXP_FLAGS_VERS);
  switch (type)
  {
    case PCI_EXP_TYPE_ENDPOINT:
      printf("Endpoint");
      break;
    case PCI_EXP_TYPE_LEG_END:
      printf("Legacy Endpoint");
      break;
    case PCI_EXP_TYPE_ROOT_PORT:
      slot = cap & PCI_EXP_FLAGS_SLOT;
      printf("Root Port (Slot%c)", FLAG(cap, PCI_EXP_FLAGS_SLOT));
      break;
    case PCI_EXP_TYPE_UPSTREAM:
      printf("Upstream Port");
      break;
    case PCI_EXP_TYPE_DOWNSTREAM:
      slot = cap & PCI_EXP_FLAGS_SLOT;
      printf("Downstream Port (Slot%c)", FLAG(cap, PCI_EXP_FLAGS_SLOT));
      break;
    case PCI_EXP_TYPE_PCI_BRIDGE:
      printf("PCI-Express to PCI/PCI-X Bridge");
      break;
    case PCI_EXP_TYPE_PCIE_BRIDGE:
      slot = cap & PCI_EXP_FLAGS_SLOT;
      printf("PCI/PCI-X to PCI-Express Bridge (Slot%c)", FLAG(cap, PCI_EXP_FLAGS_SLOT));
      break;
    case PCI_EXP_TYPE_ROOT_INT_EP:
      link = 0;
      printf("Root Complex Integrated Endpoint");
      break;
    case PCI_EXP_TYPE_ROOT_EC:
      link = 0;
      printf("Root Complex Event Collector");
      break;
    default:
      printf("Unknown type %d", type);
  }
  printf(", MSI %02x\n", (cap & PCI_EXP_FLAGS_IRQ) >> 9);
  if (verbose < 2)
    return type;

  size = 16;
  if (slot)
    size = 24;
  if (type == PCI_EXP_TYPE_ROOT_PORT)
    size = 32;

  cap_express_dev(d, where, type);
  if (link)
    cap_express_link(d, where, type);
  if (slot)
    cap_express_slot(d, where);
  if (type == PCI_EXP_TYPE_ROOT_PORT)
    cap_express_root(d, where);

  if ((cap & PCI_EXP_FLAGS_VERS) < 2)
    return type;

  size = 16;
  if (slot)
    size = 24;

  cap_express_dev2(d, where, type);
  if (link)
    cap_express_link2(d, where, type);
  if (slot)
    cap_express_slot2(d, where);
  return type;
}

void show_ext_caps(struct pci_dev *d, int type);

void show_caps(struct pci_dev *d, int where)
{
  int can_have_ext_caps = 0;
  int type = -1;

  if (get_conf_word(d, PCI_STATUS) & PCI_STATUS_CAP_LIST)
  {
    u8 been_there[256];
    where = get_conf_byte(d, where) & ~3;
    memset(been_there, 0, 256);
    while (where)
    {
      int id, next, cap;
      printf("\tCapabilities: ");
      id = get_conf_byte(d, where + PCI_CAP_LIST_ID);
      next = get_conf_byte(d, where + PCI_CAP_LIST_NEXT) & ~3;
      cap = get_conf_word(d, where + PCI_CAP_FLAGS);
      printf("[%02x] ", where);
      if (been_there[where]++)
      {
        printf("<chain looped>\n");
        break;
      }
      if (id == 0xff)
      {
        printf("<chain broken>\n");
        break;
      }
      switch (id)
      {
        case PCI_CAP_ID_PM:
          cap_pm(d, where, cap);
          break;
        case PCI_CAP_ID_AGP:
          cap_agp(d, where, cap);
          break;
        case PCI_CAP_ID_VPD:
          printf("cap_vpd()\n");//cap_vpd(d);
          break;
        case PCI_CAP_ID_SLOTID:
          printf("cap_slotid()\n");//cap_slotid(cap);
          break;
        case PCI_CAP_ID_MSI:
          cap_msi(d, where, cap);
          break;
        case PCI_CAP_ID_CHSWP:
          printf("CompactPCI hot-swap <?>\n");
          break;
        case PCI_CAP_ID_PCIX:
          cap_pcix(d, where);
          can_have_ext_caps = 1;
          break;
        case PCI_CAP_ID_HT:
          printf("cap_ht()\n");//cap_ht(d, where, cap);
          break;
        case PCI_CAP_ID_VNDR:
          show_vendor_caps(d, where, cap);
          break;
        case PCI_CAP_ID_DBG:
          cap_debug_port(cap);
          break;
        case PCI_CAP_ID_CCRC:
          printf("CompactPCI central resource control <?>\n");
          break;
        case PCI_CAP_ID_HOTPLUG:
          printf("Hot-plug capable\n");
          break;
        case PCI_CAP_ID_SSVID:
          cap_ssvid(d, where);
          break;
        case PCI_CAP_ID_AGP3:
          printf("AGP3 <?>\n");
          break;
        case PCI_CAP_ID_SECURE:
          printf("Secure device <?>\n");
          break;
        case PCI_CAP_ID_EXP:
          type = cap_express(d, where, cap);
          can_have_ext_caps = 1;
          break;
        case PCI_CAP_ID_MSIX:
          printf("cap_msix()\n");//cap_msix(d, where, cap);
          break;
        case PCI_CAP_ID_SATA:
          cap_sata_hba(d, where, cap);
          break;
        case PCI_CAP_ID_AF:
          cap_af(d, where);
          break;
        case PCI_CAP_ID_EA:
          printf("cap_ea()\n");//cap_ea(d, where, cap);
          break;
        default:
          printf("#%02x [%04x]\n", id, cap);
      }
      where = next;
    }
  }
  if (can_have_ext_caps)
    show_ext_caps(d, type);
}

static void cap_tph(struct pci_dev *d, int where)
{
  u32 tph_cap;
  printf("Transaction Processing Hints\n");
  if (verbose < 2)
    return;

  tph_cap = get_conf_long(d, where + PCI_TPH_CAPABILITIES);

  if (tph_cap & PCI_TPH_INTVEC_SUP)
    printf("\t\tInterrupt vector mode supported\n");
  if (tph_cap & PCI_TPH_DEV_SUP)
    printf("\t\tDevice specific mode supported\n");
  if (tph_cap & PCI_TPH_EXT_REQ_SUP)
    printf("\t\tExtended requester support\n");

  switch (tph_cap & PCI_TPH_ST_LOC_MASK) {
  case PCI_TPH_ST_NONE:
    printf("\t\tNo steering table available\n");
    break;
  case PCI_TPH_ST_CAP:
    printf("\t\tSteering table in TPH capability structure\n");
    break;
  case PCI_TPH_ST_MSIX:
    printf("\t\tSteering table in MSI-X table\n");
    break;
  default:
    printf("\t\tReserved steering table location\n");
    break;
  }
}

static u32 cap_ltr_scale(u8 scale)
{
  return 1 << (scale * 5);
}

static void cap_ltr(struct pci_dev *d, int where)
{
  u32 scale;
  u16 snoop, nosnoop;
  printf("Latency Tolerance Reporting\n");
  if (verbose < 2)
    return;

  snoop = get_conf_word(d, where + PCI_LTR_MAX_SNOOP);
  scale = cap_ltr_scale((snoop >> PCI_LTR_SCALE_SHIFT) & PCI_LTR_SCALE_MASK);
  printf("\t\tMax snoop latency: %lldns\n",
    ((unsigned long long)snoop & PCI_LTR_VALUE_MASK) * scale);

  nosnoop = get_conf_word(d, where + PCI_LTR_MAX_NOSNOOP);
  scale = cap_ltr_scale((nosnoop >> PCI_LTR_SCALE_SHIFT) & PCI_LTR_SCALE_MASK);
  printf("\t\tMax no snoop latency: %lldns\n",
    ((unsigned long long)nosnoop & PCI_LTR_VALUE_MASK) * scale);
}

static void cap_aer(struct pci_dev *d, int where, int type)
{
  u32 l, l0, l1, l2, l3;
  u16 w;

  printf("Advanced Error Reporting\n");
  if (verbose < 2)
    return;

  l = get_conf_long(d, where + PCI_ERR_UNCOR_STATUS);
  printf("\t\tUESta:\tDLP%c SDES%c TLP%c FCP%c CmpltTO%c CmpltAbrt%c UnxCmplt%c RxOF%c "
    "MalfTLP%c ECRC%c UnsupReq%c ACSViol%c\n",
    FLAG(l, PCI_ERR_UNC_DLP), FLAG(l, PCI_ERR_UNC_SDES), FLAG(l, PCI_ERR_UNC_POISON_TLP),
    FLAG(l, PCI_ERR_UNC_FCP), FLAG(l, PCI_ERR_UNC_COMP_TIME), FLAG(l, PCI_ERR_UNC_COMP_ABORT),
    FLAG(l, PCI_ERR_UNC_UNX_COMP), FLAG(l, PCI_ERR_UNC_RX_OVER), FLAG(l, PCI_ERR_UNC_MALF_TLP),
    FLAG(l, PCI_ERR_UNC_ECRC), FLAG(l, PCI_ERR_UNC_UNSUP), FLAG(l, PCI_ERR_UNC_ACS_VIOL));
  l = get_conf_long(d, where + PCI_ERR_UNCOR_MASK);
  printf("\t\tUEMsk:\tDLP%c SDES%c TLP%c FCP%c CmpltTO%c CmpltAbrt%c UnxCmplt%c RxOF%c "
    "MalfTLP%c ECRC%c UnsupReq%c ACSViol%c\n",
    FLAG(l, PCI_ERR_UNC_DLP), FLAG(l, PCI_ERR_UNC_SDES), FLAG(l, PCI_ERR_UNC_POISON_TLP),
    FLAG(l, PCI_ERR_UNC_FCP), FLAG(l, PCI_ERR_UNC_COMP_TIME), FLAG(l, PCI_ERR_UNC_COMP_ABORT),
    FLAG(l, PCI_ERR_UNC_UNX_COMP), FLAG(l, PCI_ERR_UNC_RX_OVER), FLAG(l, PCI_ERR_UNC_MALF_TLP),
    FLAG(l, PCI_ERR_UNC_ECRC), FLAG(l, PCI_ERR_UNC_UNSUP), FLAG(l, PCI_ERR_UNC_ACS_VIOL));
  l = get_conf_long(d, where + PCI_ERR_UNCOR_SEVER);
  printf("\t\tUESvrt:\tDLP%c SDES%c TLP%c FCP%c CmpltTO%c CmpltAbrt%c UnxCmplt%c RxOF%c "
    "MalfTLP%c ECRC%c UnsupReq%c ACSViol%c\n",
    FLAG(l, PCI_ERR_UNC_DLP), FLAG(l, PCI_ERR_UNC_SDES), FLAG(l, PCI_ERR_UNC_POISON_TLP),
    FLAG(l, PCI_ERR_UNC_FCP), FLAG(l, PCI_ERR_UNC_COMP_TIME), FLAG(l, PCI_ERR_UNC_COMP_ABORT),
    FLAG(l, PCI_ERR_UNC_UNX_COMP), FLAG(l, PCI_ERR_UNC_RX_OVER), FLAG(l, PCI_ERR_UNC_MALF_TLP),
    FLAG(l, PCI_ERR_UNC_ECRC), FLAG(l, PCI_ERR_UNC_UNSUP), FLAG(l, PCI_ERR_UNC_ACS_VIOL));
  l = get_conf_long(d, where + PCI_ERR_COR_STATUS);
  printf("\t\tCESta:\tRxErr%c BadTLP%c BadDLLP%c Rollover%c Timeout%c NonFatalErr%c\n",
    FLAG(l, PCI_ERR_COR_RCVR), FLAG(l, PCI_ERR_COR_BAD_TLP), FLAG(l, PCI_ERR_COR_BAD_DLLP),
    FLAG(l, PCI_ERR_COR_REP_ROLL), FLAG(l, PCI_ERR_COR_REP_TIMER), FLAG(l, PCI_ERR_COR_REP_ANFE));
  l = get_conf_long(d, where + PCI_ERR_COR_MASK);
  printf("\t\tCEMsk:\tRxErr%c BadTLP%c BadDLLP%c Rollover%c Timeout%c NonFatalErr%c\n",
    FLAG(l, PCI_ERR_COR_RCVR), FLAG(l, PCI_ERR_COR_BAD_TLP), FLAG(l, PCI_ERR_COR_BAD_DLLP),
    FLAG(l, PCI_ERR_COR_REP_ROLL), FLAG(l, PCI_ERR_COR_REP_TIMER), FLAG(l, PCI_ERR_COR_REP_ANFE));
  l = get_conf_long(d, where + PCI_ERR_CAP);
  printf("\t\tAERCap:\tFirst Error Pointer: %02x, ECRCGenCap%c ECRCGenEn%c ECRCChkCap%c ECRCChkEn%c\n"
    "\t\t\tMultHdrRecCap%c MultHdrRecEn%c TLPPfxPres%c HdrLogCap%c\n",
    PCI_ERR_CAP_FEP(l), FLAG(l, PCI_ERR_CAP_ECRC_GENC), FLAG(l, PCI_ERR_CAP_ECRC_GENE),
    FLAG(l, PCI_ERR_CAP_ECRC_CHKC), FLAG(l, PCI_ERR_CAP_ECRC_CHKE),
    FLAG(l, PCI_ERR_CAP_MULT_HDRC), FLAG(l, PCI_ERR_CAP_MULT_HDRE),
    FLAG(l, PCI_ERR_CAP_TLP_PFX), FLAG(l, PCI_ERR_CAP_HDR_LOG));

  l0 = get_conf_long(d, where + PCI_ERR_HEADER_LOG);
  l1 = get_conf_long(d, where + PCI_ERR_HEADER_LOG + 4);
  l2 = get_conf_long(d, where + PCI_ERR_HEADER_LOG + 8);
  l3 = get_conf_long(d, where + PCI_ERR_HEADER_LOG + 12);
  printf("\t\tHeaderLog: %08x %08x %08x %08x\n", l0, l1, l2, l3);

  if (type == PCI_EXP_TYPE_ROOT_PORT || type == PCI_EXP_TYPE_ROOT_EC)
  {
    l = get_conf_long(d, where + PCI_ERR_ROOT_COMMAND);
    printf("\t\tRootCmd: CERptEn%c NFERptEn%c FERptEn%c\n",
      FLAG(l, PCI_ERR_ROOT_CMD_COR_EN),
      FLAG(l, PCI_ERR_ROOT_CMD_NONFATAL_EN),
      FLAG(l, PCI_ERR_ROOT_CMD_FATAL_EN));

    l = get_conf_long(d, where + PCI_ERR_ROOT_STATUS);
    printf("\t\tRootSta: CERcvd%c MultCERcvd%c UERcvd%c MultUERcvd%c\n"
      "\t\t\t FirstFatal%c NonFatalMsg%c FatalMsg%c IntMsg %d\n",
      FLAG(l, PCI_ERR_ROOT_COR_RCV),
      FLAG(l, PCI_ERR_ROOT_MULTI_COR_RCV),
      FLAG(l, PCI_ERR_ROOT_UNCOR_RCV),
      FLAG(l, PCI_ERR_ROOT_MULTI_UNCOR_RCV),
      FLAG(l, PCI_ERR_ROOT_FIRST_FATAL),
      FLAG(l, PCI_ERR_ROOT_NONFATAL_RCV),
      FLAG(l, PCI_ERR_ROOT_FATAL_RCV),
      PCI_ERR_MSG_NUM(l));

    w = get_conf_word(d, where + PCI_ERR_ROOT_COR_SRC);
    printf("\t\tErrorSrc: ERR_COR: %04x ", w);

    w = get_conf_word(d, where + PCI_ERR_ROOT_SRC);
    printf("ERR_FATAL/NONFATAL: %04x\n", w);
  }
}

static void cap_dpc(struct pci_dev *d, int where)
{
  u16 l;

  printf("Downstream Port Containment\n");
  if (verbose < 2)
    return;

  l = get_conf_word(d, where + PCI_DPC_CAP);
  printf("\t\tDpcCap:\tINT Msg #%d, RPExt%c PoisonedTLP%c SwTrigger%c RP PIO Log %d, DL_ActiveErr%c\n",
    PCI_DPC_CAP_INT_MSG(l), FLAG(l, PCI_DPC_CAP_RP_EXT), FLAG(l, PCI_DPC_CAP_TLP_BLOCK),
    FLAG(l, PCI_DPC_CAP_SW_TRIGGER), PCI_DPC_CAP_RP_LOG(l), FLAG(l, PCI_DPC_CAP_DL_ACT_ERR));

  l = get_conf_word(d, where + PCI_DPC_CTL);
  printf("\t\tDpcCtl:\tTrigger:%x Cmpl%c INT%c ErrCor%c PoisonedTLP%c SwTrigger%c DL_ActiveErr%c\n",
    PCI_DPC_CTL_TRIGGER(l), FLAG(l, PCI_DPC_CTL_CMPL), FLAG(l, PCI_DPC_CTL_INT),
    FLAG(l, PCI_DPC_CTL_ERR_COR), FLAG(l, PCI_DPC_CTL_TLP), FLAG(l, PCI_DPC_CTL_SW_TRIGGER),
    FLAG(l, PCI_DPC_CTL_DL_ACTIVE));

  l = get_conf_word(d, where + PCI_DPC_STATUS);
  printf("\t\tDpcSta:\tTrigger%c Reason:%02x INT%c RPBusy%c TriggerExt:%02x RP PIO ErrPtr:%02x\n",
    FLAG(l, PCI_DPC_STS_TRIGGER), PCI_DPC_STS_REASON(l), FLAG(l, PCI_DPC_STS_INT),
    FLAG(l, PCI_DPC_STS_RP_BUSY), PCI_DPC_STS_TRIGGER_EXT(l), PCI_DPC_STS_PIO_FEP(l));

  l = get_conf_word(d, where + PCI_DPC_SOURCE);
  printf("\t\tSource:\t%04x\n", l);
}

static void cap_acs(struct pci_dev *d, int where)
{
  u16 w;

  printf("Access Control Services\n");
  if (verbose < 2)
    return;

  w = get_conf_word(d, where + PCI_ACS_CAP);
  printf("\t\tACSCap:\tSrcValid%c TransBlk%c ReqRedir%c CmpltRedir%c UpstreamFwd%c EgressCtrl%c "
    "DirectTrans%c\n",
    FLAG(w, PCI_ACS_CAP_VALID), FLAG(w, PCI_ACS_CAP_BLOCK), FLAG(w, PCI_ACS_CAP_REQ_RED),
    FLAG(w, PCI_ACS_CAP_CMPLT_RED), FLAG(w, PCI_ACS_CAP_FORWARD), FLAG(w, PCI_ACS_CAP_EGRESS),
    FLAG(w, PCI_ACS_CAP_TRANS));
  w = get_conf_word(d, where + PCI_ACS_CTRL);
  printf("\t\tACSCtl:\tSrcValid%c TransBlk%c ReqRedir%c CmpltRedir%c UpstreamFwd%c EgressCtrl%c "
    "DirectTrans%c\n",
    FLAG(w, PCI_ACS_CTRL_VALID), FLAG(w, PCI_ACS_CTRL_BLOCK), FLAG(w, PCI_ACS_CTRL_REQ_RED),
    FLAG(w, PCI_ACS_CTRL_CMPLT_RED), FLAG(w, PCI_ACS_CTRL_FORWARD), FLAG(w, PCI_ACS_CTRL_EGRESS),
    FLAG(w, PCI_ACS_CTRL_TRANS));
}

static void cap_ari(struct pci_dev *d, int where)
{
  u16 w;

  printf("Alternative Routing-ID Interpretation (ARI)\n");
  if (verbose < 2)
    return;

  w = get_conf_word(d, where + PCI_ARI_CAP);
  printf("\t\tARICap:\tMFVC%c ACS%c, Next Function: %d\n",
    FLAG(w, PCI_ARI_CAP_MFVC), FLAG(w, PCI_ARI_CAP_ACS),
    PCI_ARI_CAP_NFN(w));
  w = get_conf_word(d, where + PCI_ARI_CTRL);
  printf("\t\tARICtl:\tMFVC%c ACS%c, Function Group: %d\n",
    FLAG(w, PCI_ARI_CTRL_MFVC), FLAG(w, PCI_ARI_CTRL_ACS),
    PCI_ARI_CTRL_FG(w));
}

static void cap_ats(struct pci_dev *d, int where)
{
  u16 w;

  printf("Address Translation Service (ATS)\n");
  if (verbose < 2)
    return;

  w = get_conf_word(d, where + PCI_ATS_CAP);
  printf("\t\tATSCap:\tInvalidate Queue Depth: %02x\n", PCI_ATS_CAP_IQD(w));
  w = get_conf_word(d, where + PCI_ATS_CTRL);
  printf("\t\tATSCtl:\tEnable%c, Smallest Translation Unit: %02x\n",
    FLAG(w, PCI_ATS_CTRL_ENABLE), PCI_ATS_CTRL_STU(w));
}

static void cap_pri(struct pci_dev *d, int where)
{
  u16 w;
  u32 l;

  printf("Page Request Interface (PRI)\n");
  if (verbose < 2)
    return;

  w = get_conf_word(d, where + PCI_PRI_CTRL);
  printf("\t\tPRICtl: Enable%c Reset%c\n",
    FLAG(w, PCI_PRI_CTRL_ENABLE), FLAG(w, PCI_PRI_CTRL_RESET));
  w = get_conf_word(d, where + PCI_PRI_STATUS);
  printf("\t\tPRISta: RF%c UPRGI%c Stopped%c\n",
    FLAG(w, PCI_PRI_STATUS_RF), FLAG(w, PCI_PRI_STATUS_UPRGI),
    FLAG(w, PCI_PRI_STATUS_STOPPED));
  l = get_conf_long(d, where + PCI_PRI_MAX_REQ);
  printf("\t\tPage Request Capacity: %08x, ", l);
  l = get_conf_long(d, where + PCI_PRI_ALLOC_REQ);
  printf("Page Request Allocation: %08x\n", l);
}

static void cap_pasid(struct pci_dev *d, int where)
{
  u16 w;

  printf("Process Address Space ID (PASID)\n");
  if (verbose < 2)
    return;

  w = get_conf_word(d, where + PCI_PASID_CAP);
  printf("\t\tPASIDCap: Exec%c Priv%c, Max PASID Width: %02x\n",
    FLAG(w, PCI_PASID_CAP_EXEC), FLAG(w, PCI_PASID_CAP_PRIV),
    PCI_PASID_CAP_WIDTH(w));
  w = get_conf_word(d, where + PCI_PASID_CTRL);
  printf("\t\tPASIDCtl: Enable%c Exec%c Priv%c\n",
    FLAG(w, PCI_PASID_CTRL_ENABLE), FLAG(w, PCI_PASID_CTRL_EXEC),
    FLAG(w, PCI_PASID_CTRL_PRIV));
}

static void cap_sriov(struct pci_dev *d, int where)
{
  u16 b;
  u16 w;
  u32 l;
  int i;

  printf("Single Root I/O Virtualization (SR-IOV)\n");
  if (verbose < 2)
    return;

  l = get_conf_long(d, where + PCI_IOV_CAP);
  printf("\t\tIOVCap:\tMigration%c, Interrupt Message Number: %03x\n",
    FLAG(l, PCI_IOV_CAP_VFM), PCI_IOV_CAP_IMN(l));
  w = get_conf_word(d, where + PCI_IOV_CTRL);
  printf("\t\tIOVCtl:\tEnable%c Migration%c Interrupt%c MSE%c ARIHierarchy%c\n",
    FLAG(w, PCI_IOV_CTRL_VFE), FLAG(w, PCI_IOV_CTRL_VFME),
    FLAG(w, PCI_IOV_CTRL_VFMIE), FLAG(w, PCI_IOV_CTRL_MSE),
    FLAG(w, PCI_IOV_CTRL_ARI));
  w = get_conf_word(d, where + PCI_IOV_STATUS);
  printf("\t\tIOVSta:\tMigration%c\n", FLAG(w, PCI_IOV_STATUS_MS));
  w = get_conf_word(d, where + PCI_IOV_INITIALVF);
  printf("\t\tInitial VFs: %d, ", w);
  w = get_conf_word(d, where + PCI_IOV_TOTALVF);
  printf("Total VFs: %d, ", w);
  w = get_conf_word(d, where + PCI_IOV_NUMVF);
  printf("Number of VFs: %d, ", w);
  b = get_conf_byte(d, where + PCI_IOV_FDL);
  printf("Function Dependency Link: %02x\n", b);
  w = get_conf_word(d, where + PCI_IOV_OFFSET);
  printf("\t\tVF offset: %d, ", w);
  w = get_conf_word(d, where + PCI_IOV_STRIDE);
  printf("stride: %d, ", w);
  w = get_conf_word(d, where + PCI_IOV_DID);
  printf("Device ID: %04x\n", w);
  l = get_conf_long(d, where + PCI_IOV_SUPPS);
  printf("\t\tSupported Page Size: %08x, ", l);
  l = get_conf_long(d, where + PCI_IOV_SYSPS);
  printf("System Page Size: %08x\n", l);

  for (i = 0; i < PCI_IOV_NUM_BAR; i++)
  {
    u32 addr;
    int type;
    u32 h;
    l = get_conf_long(d, where + PCI_IOV_BAR_BASE + 4*i);
    if (l == 0xffffffff)
      l = 0;
    if (!l)
      continue;
    printf("\t\tRegion %d: Memory at ", i);
    addr = l & PCI_ADDR_MEM_MASK;
    type = l & PCI_BASE_ADDRESS_MEM_TYPE_MASK;
    if (type == PCI_BASE_ADDRESS_MEM_TYPE_64)
    {
      i++;
       h = get_conf_long(d, where + PCI_IOV_BAR_BASE + (i*4));
       printf("%08x", h);
    }
    printf("%08x (%s-bit, %sprefetchable)\n",
      addr,
      (type == PCI_BASE_ADDRESS_MEM_TYPE_32) ? "32" : "64",
      (l & PCI_BASE_ADDRESS_MEM_PREFETCH) ? "" : "non-");
  }

  l = get_conf_long(d, where + PCI_IOV_MSAO);
  printf("\t\tVF Migration: offset: %08x, BIR: %x\n", PCI_IOV_MSA_OFFSET(l),
    PCI_IOV_MSA_BIR(l));
}

static void cap_vc(struct pci_dev *d, int where)
{
  u32 cr1, cr2;
  u16 ctrl, status;
  int evc_cnt;
  int arb_table_pos;
  int i, j;
  static const char ref_clocks[][6] = { "100ns" };
  static const char arb_selects[8][7] = { "Fixed", "WRR32", "WRR64", "WRR128", "??4", "??5", "??6", "??7" };
  static const char vc_arb_selects[8][8] = { "Fixed", "WRR32", "WRR64", "WRR128", "TWRR128", "WRR256", "??6", "??7" };
  char buf[8];

  printf("Virtual Channel\n");
  if (verbose < 2)
    return;

  cr1 = get_conf_long(d, where + PCI_VC_PORT_REG1);
  cr2 = get_conf_long(d, where + PCI_VC_PORT_REG2);
  ctrl = get_conf_word(d, where + PCI_VC_PORT_CTRL);
  status = get_conf_word(d, where + PCI_VC_PORT_STATUS);

  evc_cnt = BITS(cr1, 0, 3);
  printf("\t\tCaps:\tLPEVC=%d RefClk=%s PATEntryBits=%d\n",
    BITS(cr1, 4, 3),
    TABLE(ref_clocks, BITS(cr1, 8, 2), buf),
    1 << BITS(cr1, 10, 2));

  printf("\t\tArb:");
  for (i=0; i<8; i++)
    if (arb_selects[i][0] != '?' || cr2 & (1 << i))
      printf("%c%s%c", (i ? ' ' : '\t'), arb_selects[i], FLAG(cr2, 1 << i));
  arb_table_pos = BITS(cr2, 24, 8);

  printf("\n\t\tCtrl:\tArbSelect=%s\n", TABLE(arb_selects, BITS(ctrl, 1, 3), buf));
  printf("\t\tStatus:\tInProgress%c\n", FLAG(status, 1));

  if (arb_table_pos)
  {
    arb_table_pos = where + 16*arb_table_pos;
    printf("\t\tPort Arbitration Table [%x] <?>\n", arb_table_pos);
  }

  for (i=0; i<=evc_cnt; i++)
  {
    int pos = where + PCI_VC_RES_CAP + 12*i;
    u32 rcap, rctrl;
    u16 rstatus;
    int pat_pos;

    printf("\t\tVC%d:\t", i);
    rcap = get_conf_long(d, pos);
    rctrl = get_conf_long(d, pos+4);
    rstatus = get_conf_word(d, pos+10);

    pat_pos = BITS(rcap, 24, 8);
    printf("Caps:\tPATOffset=%02x MaxTimeSlots=%d RejSnoopTrans%c\n",
      pat_pos,
      BITS(rcap, 16, 6) + 1,
      FLAG(rcap, 1 << 15));

    printf("\t\t\tArb:");
    for (j=0; j<8; j++)
      if (vc_arb_selects[j][0] != '?' || rcap & (1 << j))
        printf("%c%s%c", (j ? ' ' : '\t'), vc_arb_selects[j], FLAG(rcap, 1 << j));

    printf("\n\t\t\tCtrl:\tEnable%c ID=%d ArbSelect=%s TC/VC=%02x\n",
      FLAG(rctrl, 1 << 31),
      BITS(rctrl, 24, 3),
      TABLE(vc_arb_selects, BITS(rctrl, 17, 3), buf),
      BITS(rctrl, 0, 8));

    printf("\t\t\tStatus:\tNegoPending%c InProgress%c\n",
      FLAG(rstatus, 2),
      FLAG(rstatus, 1));

    if (pat_pos)
      printf("\t\t\tPort Arbitration Table <?>\n");
  }
}

static void cap_rclink(struct pci_dev *d, int where)
{
  u32 esd;
  int num_links;
  int i;
  static const char elt_types[][9] = { "Config", "Egress", "Internal" };
  char buf[8];

  printf("Root Complex Link\n");
  if (verbose < 2)
    return;

  esd = get_conf_long(d, where + PCI_RCLINK_ESD);
  num_links = BITS(esd, 8, 8);
  printf("\t\tDesc:\tPortNumber=%02x ComponentID=%02x EltType=%s\n",
    BITS(esd, 24, 8),
    BITS(esd, 16, 8),
    TABLE(elt_types, BITS(esd, 0, 8), buf));

  for (i=0; i<num_links; i++)
  {
    int pos = where + PCI_RCLINK_LINK1 + i*PCI_RCLINK_LINK_SIZE;
    u32 desc;
    u32 addr_lo, addr_hi;

    printf("\t\tLink%d:\t", i);
    desc = get_conf_long(d, pos + PCI_RCLINK_LINK_DESC);
    addr_lo = get_conf_long(d, pos + PCI_RCLINK_LINK_ADDR);
    addr_hi = get_conf_long(d, pos + PCI_RCLINK_LINK_ADDR + 4);

    printf("Desc:\tTargetPort=%02x TargetComponent=%02x AssocRCRB%c LinkType=%s LinkValid%c\n",
      BITS(desc, 24, 8),
      BITS(desc, 16, 8),
      FLAG(desc, 4),
      ((desc & 2) ? "Config" : "MemMapped"),
      FLAG(desc, 1));

    if (desc & 2)
    {
      int n = addr_lo & 7;
      if (!n)
        n = 8;
      printf("\t\t\tAddr:\t%02x:%02x.%d  CfgSpace=%08x%08x\n",
        BITS(addr_lo, 20, n),
        BITS(addr_lo, 15, 5),
        BITS(addr_lo, 12, 3),
        addr_hi, addr_lo);
    }
    else
      printf("\t\t\tAddr:\t%08x%08x\n", addr_hi, addr_lo);
  }
}

static void cap_evendor(struct pci_dev *d, int where)
{
  u32 hdr;

  printf("Vendor Specific Information: ");
  hdr = get_conf_long(d, where + PCI_EVNDR_HEADER);
  printf("ID=%04x Rev=%d Len=%03x <?>\n",
    BITS(hdr, 0, 16),
    BITS(hdr, 16, 4),
    BITS(hdr, 20, 12));
}

static int l1pm_calc_pwron(int scale, int value)
{
  switch (scale)
  {
    case 0:
      return 2 * value;
    case 1:
      return 10 * value;
    case 2:
      return 100 * value;
  }
  return -1;
}

static void cap_l1pm(struct pci_dev *d, int where)
{
  u32 l1_cap, val, scale;
  int time;

  printf("L1 PM Substates\n");

  if (verbose < 2)
    return;

  l1_cap = get_conf_long(d, where + PCI_L1PM_SUBSTAT_CAP);
  printf("\t\tL1SubCap: ");
  printf("PCI-PM_L1.2%c PCI-PM_L1.1%c ASPM_L1.2%c ASPM_L1.1%c L1_PM_Substates%c\n",
    FLAG(l1_cap, PCI_L1PM_SUBSTAT_CAP_PM_L12),
    FLAG(l1_cap, PCI_L1PM_SUBSTAT_CAP_PM_L11),
    FLAG(l1_cap, PCI_L1PM_SUBSTAT_CAP_ASPM_L12),
    FLAG(l1_cap, PCI_L1PM_SUBSTAT_CAP_ASPM_L11),
    FLAG(l1_cap, PCI_L1PM_SUBSTAT_CAP_L1PM_SUPP));

  if (l1_cap & PCI_L1PM_SUBSTAT_CAP_PM_L12 || l1_cap & PCI_L1PM_SUBSTAT_CAP_ASPM_L12)
  {
    printf("\t\t\t  PortCommonModeRestoreTime=%dus ", BITS(l1_cap, 8, 8));
    time = l1pm_calc_pwron(BITS(l1_cap, 16, 2), BITS(l1_cap, 19, 5));
    if (time != -1)
      printf("PortTPowerOnTime=%dus\n", time);
    else
      printf("PortTPowerOnTime=<error>\n");
  }

  val = get_conf_long(d, where + PCI_L1PM_SUBSTAT_CTL1);
  printf("\t\tL1SubCtl1: PCI-PM_L1.2%c PCI-PM_L1.1%c ASPM_L1.2%c ASPM_L1.1%c\n",
    FLAG(val, PCI_L1PM_SUBSTAT_CTL1_PM_L12),
    FLAG(val, PCI_L1PM_SUBSTAT_CTL1_PM_L11),
    FLAG(val, PCI_L1PM_SUBSTAT_CTL1_ASPM_L12),
    FLAG(val, PCI_L1PM_SUBSTAT_CTL1_ASPM_L11));

  if (l1_cap & PCI_L1PM_SUBSTAT_CAP_PM_L12 || l1_cap & PCI_L1PM_SUBSTAT_CAP_ASPM_L12)
    printf("\t\t\t   T_CommonMode=%dus", BITS(val, 8, 8));

  if (l1_cap & PCI_L1PM_SUBSTAT_CAP_ASPM_L12)
  {
    scale = BITS(val, 29, 3);
    if (scale > 5)
      printf(" LTR1.2_Threshold=<error>");
    else
      printf(" LTR1.2_Threshold=%lldns", BITS(val, 16, 10) * (unsigned long long) cap_ltr_scale(scale));
  }
  printf("\n");

  val = get_conf_long(d, where + PCI_L1PM_SUBSTAT_CTL2);
  printf("\t\tL1SubCtl2:");
  if (l1_cap & PCI_L1PM_SUBSTAT_CAP_PM_L12 || l1_cap & PCI_L1PM_SUBSTAT_CAP_ASPM_L12)
  {
    time = l1pm_calc_pwron(BITS(val, 0, 2), BITS(val, 3, 5));
    if (time != -1)
      printf(" T_PwrOn=%dus", time);
    else
      printf(" T_PwrOn=<error>");
  }
  printf("\n");
}

static void cap_ptm(struct pci_dev *d, int where)
{
  u32 buff;
  u16 clock;

  printf("Precision Time Measurement\n");

  if (verbose < 2)
    return;

  buff = get_conf_long(d, where + 4);
  printf("\t\tPTMCap: ");
  printf("Requester:%c Responder:%c Root:%c\n",
    FLAG(buff, 0x1),
    FLAG(buff, 0x2),
    FLAG(buff, 0x4));

  clock = BITS(buff, 8, 8);
  printf("\t\tPTMClockGranularity: ");
  switch (clock)
  {
    case 0x00:
      printf("Unimplemented\n");
      break;
    case 0xff:
      printf("Greater than 254ns\n");
      break;
    default:
      printf("%huns\n", clock);
  }

  buff = get_conf_long(d, where + 8);
  printf("\t\tPTMControl: ");
  printf("Enabled:%c RootSelected:%c\n",
    FLAG(buff, 0x1),
    FLAG(buff, 0x2));

  clock = BITS(buff, 8, 8);
  printf("\t\tPTMEffectiveGranularity: ");
  switch (clock)
  {
    case 0x00:
      printf("Unknown\n");
      break;
    case 0xff:
      printf("Greater than 254ns\n");
      break;
    default:
      printf("%huns\n", clock);
  }
}

static void cap_dsn(struct pci_dev *d, int where)
{
  u32 t1, t2;
  t1 = get_conf_long(d, where + 4);
  t2 = get_conf_long(d, where + 8);
  printf("Device Serial Number %02x-%02x-%02x-%02x-%02x-%02x-%02x-%02x\n",
    t2 >> 24, (t2 >> 16) & 0xff, (t2 >> 8) & 0xff, t2 & 0xff,
    t1 >> 24, (t1 >> 16) & 0xff, (t1 >> 8) & 0xff, t1 & 0xff);
}

#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#if 1
#define CONFIGNAMELEN 128
int read_extended_config_space(struct pci_dev *d)
{
  int config_space_size = 4096;
  d->config = realloc(d->config, config_space_size);
  if (d->config == NULL) {
      d->config_len = 0;
      return -1;
  }
  d->config_len = config_space_size;
  char namebuf[CONFIGNAMELEN];      /*$> tree /sys/bus/pci/devices */
  int n = snprintf(namebuf, CONFIGNAMELEN, "/sys/bus/pci/devices/%04x:%02x:%02x.%d/config",
                   d->domain, d->bus, d->dev, d->func);
  if (n < 0 || n >= CONFIGNAMELEN)
    d->access->error("File name too long");
  int fd = open(namebuf, O_RDONLY);
  if (fd < 0) { d->access->warning("Cannot open %s", namebuf); return -1; }
  ssize_t res = read(fd, d->config, config_space_size);
  close(fd);
  if (res < 0) { d->access->warning("sysfs_read: read failed: %s", strerror(errno)); return -1; }
  if (res != config_space_size) return -1;
  return 1;
}
#else
/* Альтернативный способ чтения расширенного конфигурационного пространства, не требующий привилегированного файлового доступа. */
/* Но необходимо знать начальный адрес отображения конфигурационного пространства в память, количество шин, максимальное количество
 устройств на одной шине и функций у одного устройства */
#include <sys/mman.h>
int read_extended_config_space(struct pci_dev *d)
{
  int memfd = open("/dev/mem", O_RDONLY);
  if (memfd < 0) {
    d->access->warning("Can't open /dev/mem: %s\n", strerror(errno));
    return -1;
  }
  off_t mmconfig_base = 0xf8000000; /*$> sudo cat /proc/iomem | grep "PCI MMCONFIG" */
  int buses_number = 0x40; /* [bus 00-3f] */
  int config_space_size = 4096;
  size_t mapped_size = config_space_size * 8/*func for device*/ * 32/*devices on bus*/ * buses_number;
  void* mapped_ptr = mmap(0, mapped_size, PROT_READ, MAP_PRIVATE, memfd, mmconfig_base);
  if (mapped_ptr == MAP_FAILED) {
    d->access->warning("Can't map /dev/mem for device %04x:%02x:%02x.%d, %s",
        d->domain, d->bus, d->dev, d->func, strerror(errno));
    close(memfd);
    return -1;
  }
  d->config = realloc(d->config, config_space_size);
  if (d->config) {
    off_t offset = d->bus*0x100000 + d->dev*0x8000 + d->func*0x1000;
    memcpy(d->config, (mapped_ptr + offset), config_space_size);
    d->config_len = config_space_size;
  }
  munmap(mapped_ptr, mapped_size);
  close(memfd); 
  return 1;
}
#endif

void show_ext_caps(struct pci_dev *d, int type)
{
  if (read_extended_config_space(d) < 0) return;

  int where = 0x100;
  char been_there[0x1000];
  memset(been_there, 0, 0x1000);
  do
  {
    u32 header;
    int id, version;

    header = get_conf_long(d, where);
    if (!header)
      break;
    id = header & 0xffff;
    version = (header >> 16) & 0xf;
    printf("\tCapabilities: [%03x", where);
    if (verbose > 1)
      printf(" v%d", version);
    printf("] ");
    if (been_there[where]++)
    {
      printf("<chain looped>\n");
      break;
    }
    switch (id)
    {
      case PCI_EXT_CAP_ID_AER:
        cap_aer(d, where, type);
        break;
      case PCI_EXT_CAP_ID_DPC:
        cap_dpc(d, where);
        break;
      case PCI_EXT_CAP_ID_VC:
      case PCI_EXT_CAP_ID_VC2:
        cap_vc(d, where);
        break;
      case PCI_EXT_CAP_ID_DSN:
        cap_dsn(d, where);
        break;
      case PCI_EXT_CAP_ID_PB:
        printf("Power Budgeting <?>\n");
        break;
      case PCI_EXT_CAP_ID_RCLINK:
        cap_rclink(d, where);
        break;
      case PCI_EXT_CAP_ID_RCILINK:
        printf("Root Complex Internal Link <?>\n");
        break;
      case PCI_EXT_CAP_ID_RCECOLL:
        printf("Root Complex Event Collector <?>\n");
        break;
      case PCI_EXT_CAP_ID_MFVC:
        printf("Multi-Function Virtual Channel <?>\n");
        break;
      case PCI_EXT_CAP_ID_RBCB:
        printf("Root Bridge Control Block <?>\n");
        break;
      case PCI_EXT_CAP_ID_VNDR:
        cap_evendor(d, where);
        break;
      case PCI_EXT_CAP_ID_ACS:
        cap_acs(d, where);
        break;
      case PCI_EXT_CAP_ID_ARI:
        cap_ari(d, where);
        break;
      case PCI_EXT_CAP_ID_ATS:
        cap_ats(d, where);
        break;
      case PCI_EXT_CAP_ID_SRIOV:
        cap_sriov(d, where);
        break;
      case PCI_EXT_CAP_ID_PRI:
        cap_pri(d, where);
        break;
      case PCI_EXT_CAP_ID_TPH:
        cap_tph(d, where);
        break;
      case PCI_EXT_CAP_ID_LTR:
        cap_ltr(d, where);
        break;
      case PCI_EXT_CAP_ID_PASID:
        cap_pasid(d, where);
        break;
      case PCI_EXT_CAP_ID_L1PM:
        cap_l1pm(d, where);
        break;
      case PCI_EXT_CAP_ID_PTM:
        cap_ptm(d, where);
        break;
      default:
        printf("#%02x\n", id);
        break;
    }
    where = (header >> 20) & ~3;
  } while (where);
}

int main(void)
{
  pci_filter_init(&filter);
  filter.device_class = 0x200; /* netcards */

  struct pci_access *pacc = pci_alloc();
  verbose = 2;

  pci_init(pacc);
  pci_scan_bus(pacc);

  for (struct pci_dev *p = pacc->devices; p; p = p->next)
  {
    if (!pci_filter_match(&filter, p)) continue;
    pci_fill_info(p, PCI_FILL_IDENT | PCI_FILL_CLASS | PCI_FILL_EXT_CAPS);
    printf("\nDevice %02x:%02x.%d [%04x]\tVendor %04x:%04x\n", p->bus, p->dev, p->func, p->device_class, p->vendor_id, p->device_id);
    int config_bufsize = 256;
    u8 *config = malloc(config_bufsize);
    if (config == NULL) continue;
    if (!pci_read_block(p, 0, config, config_bufsize))
    {
      fprintf(stderr, "Unable to read the standard configuration space header of device %04x:%02x:%02x.%d\n",
              p->domain, p->bus, p->dev, p->func);
      seen_errors++;
    }
    p->config = config; p->config_len = config_bufsize;
    p->hdrtype = config[PCI_HEADER_TYPE] & 0x7f;
    show_caps(p, PCI_CAPABILITY_LIST);
    free(p->config);
  }
  
  pci_cleanup(pacc);
  return (seen_errors ? 1 : 0);
}
