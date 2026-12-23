PCIe-caps
PCI Express Capabilities
Сканирует шину на предмет новых PCI Express устройств и выводит информацию из Extended Config Space

компиляция:
  gcc -o pcie-caps pcie-caps.c pcilib.c
запуск:
  sudo ./pcie-caps
(без 'sudo' расширенное конфигурационное пространство недоступно)
