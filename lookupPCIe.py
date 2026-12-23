#!/usr/bin/python3
import subprocess
import re


def combine_dicts(recs):
    """Combine a list of recs, appending values to matching keys"""
    if not recs:
        return None
    if len(recs) == 1:
        return recs.pop()
    new_rec = {}
    for rec in recs:
        for k, v in rec.iteritems():
            if k in new_rec:
                new_rec[k] = "%s, %s" % (new_rec[k], v)
            else:
                new_rec[k] = v
    return new_rec


class LspciParser():
    """Parser object for the output of lspci -nnmm"""
    LABEL_REGEX = r'[\w+\ \.\,\:\+\&\-\/\[\]\(\)]+'
    CODE_REGEX = r'[0-9a-fA-F]{4}'
    BUSID_REGEX = r'[0-9a-fA-F]{4}:[0-9a-fA-F]{2}:[0-9a-fA-F]{2}\.[0-9a-fA-F]'
    ITEM_REGEXS = [
        r'(?P<pci_device_bus_id>(' + BUSID_REGEX + r'))\ "(?P<pci_device_class_name>' + LABEL_REGEX + r')\ \[(?P<pci_device_class>' + CODE_REGEX + r')\]"' \
      + r'\ "(?P<pci_vendor_name>' + LABEL_REGEX + r')\ \[(?P<pci_vendor_id>' + CODE_REGEX + r')\]"\ "(?P<pci_device_name>' + LABEL_REGEX + r')\ \[(?P<pci_device_id>' + CODE_REGEX + r')\]"' \
      + r'\ .*\"((?P<pci_subvendor_name>' + LABEL_REGEX + r')\ \[(?P<pci_subvendor_id>' + CODE_REGEX + r')\])*"\ "((?P<pci_subdevice_name>' + LABEL_REGEX + r')\ \[(?P<pci_subdevice_id>' + CODE_REGEX + r')\])*',
    ]
    ITEM_SEPARATOR = '\n'
    DATA = None

    def __init__(self, data, regexs=None, separator=None):
        self.set_data(data)
        self.set_regexs(regexs)
        self.set_separator(separator)

    def set_data(self, data):
        self.DATA = data.strip()

    def set_regexs(self, regexs):
        if regexs:
            self.ITEM_REGEXS = regexs

    def set_separator(self, separator):
        if separator:
            self.ITEM_separator = separator

    def parse_item(self, item):
        rec = {}
        for regex in self.ITEM_REGEXS:
            matches = [m.groupdict() for m in re.finditer(regex, item)]
            mdicts = combine_dicts(matches)
            if mdicts:
                rec = dict(rec.items() + mdicts.items())
        return rec

    def parse(self):
        if not self.ITEM_SEPARATOR:
            return [self.parse_item(self.DATA)]
        else:
            recs = []
            for data in self.DATA.split(self.ITEM_SEPARATOR):
                rec = self.parse_item(data)
                recs.append(rec)
            return recs


def exec_command(cmd):
    cmdstr = ' '.join(cmd)
    process = subprocess.Popen(cmdstr, stdout=subprocess.PIPE, shell=True)
    stdout, stderr = process.communicate()
    if process.returncode == 0:
        return stdout
    else:
        return None


def get_pci_devices():
    lspci_data = exec_command(['lspci', '-nnmm -D'])
    parser = LspciParser(lspci_data)
    return filter(None, parser.parse())


def read_config_space(config_name):
    config_data = exec_command(['cat', config_name])
    return bytearray(config_data)


def get_conf_byte(config, pos):
    if pos+1 > len(config): return 0
    return config[pos]

def get_conf_word(config, pos):
    if pos+2 > len(config): return 0
    return config[pos] | (config[pos+1] << 8)

def get_conf_long(config, pos):
    if pos+4 > len(config): return 0
    return config[pos] | (config[pos+1] << 8) | (config[pos+2] << 16) | (config[pos+3] << 24)


def show_ext_caps(config_space):
    where = 0x100
    while True:
        header = get_conf_long(config_space, where)
        if not header: break
        id = header & 0xffff
        print('Capabilities: [%x]  CAP_ID: %x' % (where, id))
        where = (header >> 20) & ~3
        if not where: break


def show_caps(config_space):
    PCI_CAPABILITY_LIST = 0x34 # Offset of first capability list entry
    PCI_CAP_LIST_ID = 0 # Capability ID
    PCI_CAP_LIST_NEXT = 1 # Next capability in the list
    PCI_CAP_FLAGS = 2 # Capability defined flags
    PCI_CAP_ID_EXP = 0x10 # PCI Express device
    have_ext_caps = False
    where = get_conf_byte(config_space, PCI_CAPABILITY_LIST) & ~3
    while where:
        id = get_conf_byte(config_space, where + PCI_CAP_LIST_ID)
        next = get_conf_byte(config_space, where + PCI_CAP_LIST_NEXT) & ~3
        cap = get_conf_word(config_space, where + PCI_CAP_FLAGS)
        print('Capabilities: [%x]  CAP_ID: %x' % (where, id))
        if id == PCI_CAP_ID_EXP:
            have_ext_caps = True
        where = next
    if have_ext_caps: show_ext_caps(config_space)


def extract_serial_number(config_space):
    PCI_EXT_CAP_ID_DSN = 0x03 # Device Serial Number
    where = 0x100
    while True:
        header = get_conf_long(config_space, where)
        if not header: break
        id = header & 0xffff
        if id == PCI_EXT_CAP_ID_DSN:
            t1 = get_conf_long(config_space, where + 4)
            t2 = get_conf_long(config_space, where + 8)
            print('Device Serial Number: %02x-%02x-%02x-%02x-%02x-%02x-%02x-%02x' % \
                  (t2 >> 24, (t2 >> 16) & 0xff, (t2 >> 8) & 0xff, t2 & 0xff, \
                   t1 >> 24, (t1 >> 16) & 0xff, (t1 >> 8) & 0xff, t1 & 0xff))
        where = (header >> 20) & ~3
        if not where: break


DEVICE_CLASS_NETCARDS = '0200'

if __name__ == '__main__':
    '''
    config_space = read_config_space('/sys/bus/pci/devices/0000:01:00.0/config')
    show_caps(config_space)
    extract_serial_number(config_space)
    '''
    devices = get_pci_devices()
    devices = filter(lambda d: d['pci_device_class'] == DEVICE_CLASS_NETCARDS, devices)
    for device in devices:
        print('%s  %s' % (device['pci_device_bus_id'], device['pci_device_name']))
        config_name = '/sys/bus/pci/devices/%s/config' % device['pci_device_bus_id']
        config_space = read_config_space(config_name)
        extract_serial_number(config_space)
