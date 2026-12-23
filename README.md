## PCIe-caps
### PCI Express Capabilities

Сканирует шину на предмет новых PCI Express устройств и выводит информацию из Extended Config Space

компиляция:<br>
&emsp;`gcc -o pcie-caps pcie-caps.c pcilib.c`

запуск:<br>
&emsp;`sudo ./pcie-caps`
<br>
(без *sudo* расширенное конфигурационное пространство недоступно)
