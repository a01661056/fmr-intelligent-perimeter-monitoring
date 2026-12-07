# ESP32-C3 Firmware

Miguel Gómez Carmona developed the ESP32 communications, implemented the protocols on the ESP32 side, and developed the perimeter-node firmware. Ricardo Morán Ávila designed the communication protocols and worked on system architecture, STM32 firmware, integration, and coordination. The team attribution is documented in the [project README](../../README.md#team-and-attribution).

| Platform | Selected source | Dependencies in Full V7 |
| --- | --- | --- |
| [Base A](base-a/README.md) | Gateway for both STM32 streams, the Base B link, three node links, optical coordination, and Firebase operations | Arduino-ESP32 3.3.4, NimBLE-Arduino 2.3.9, ArduinoJson 7.4.2 in the documented build, ESP-IDF TLS and Arduino FreeRTOS facilities, private deployment configuration |
| [Base B](base-b/README.md) | STM32 UART reception and bidirectional BLE transport to Base A | Arduino-ESP32 3.3.4, NimBLE-Arduino 2.3.9, shared UART codec, USB CDC on boot in the original project |
| [Perimeter nodes](perimeter-nodes/README.md) | One ESP32-C3 sketch used for all three node identities | Arduino-ESP32 3.3.4, NimBLE-Arduino 2.3.9, Arduino ADC and LEDC, and ESP32 Preferences/NVS |

The files are source selections. The original sketches supply initialization, pin assignments, other headers, and board settings. [Protocol design](../../docs/communication-protocols.md)
