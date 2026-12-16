# Скетчи Arduino для VBCore G4

Установите STM32duino и VBCoreG4_arduino_system. Из корня libcxxcanard выполните

```sh
arduino-cli compile -b STMicroelectronics:stm32:GenG4:pnum=GENERIC_G474RETX --library "$PWD" examples/Arduino/simple_echo
```

Замените последнее имя каталога, чтобы собрать другой скетч. Все скетчи используют узел 2 и Serial на скорости 115200.

- `simple_echo` возвращает значение Natural32 с порта 5000 на 5001.
- `service_echo` отвечает на запросы Echo на порту 101.
- `full_example` добавляет к Echo телеметрию на портах 5001 и 5100. Регистры `telemetry.enabled` и `control.gain` доступны для записи. В `natural32.last` можно прочитать последнее значение с порта 5000.

Для проверки запустите [одноимённый Linux-клиент](../Linux/README_ru.md).
