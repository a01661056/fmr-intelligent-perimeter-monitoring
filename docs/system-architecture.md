# System Architecture

![System layout from the project presentation](../assets/system-architecture.png)

Five physical units form the prototype. Two sensing bases each contain an STM32WBA54 and an ESP32-C3. Three perimeter nodes each contain an ESP32-C3. The STM32 devices collect radar, microphone and NFC data. The ESP32 in Base B bridges its STM32 to Base A. The ESP32 in Base A handles four BLE peers and relays telemetry to Firebase Realtime Database over HTTPS/TLS.

Base poses are nominally at (−1.5, −1) m and (1.5, −1) m with the forward direction along +Y. The triangular perimeter has vertices at (0, √3), (−1, 0), and (1, 0) m. Each node emits toward the next node in the optical ring and reads its incoming beam at an LDR. The node can detect an interruption locally. The gateway coordinates emitter and receiver state when switching a beam intentionally.

![Base A hardware diagram showing sensor interfaces and gateway](../assets/base-hardware.png)

| Acquisition path | Data and destination |
|---|---|
| LD2450 → USART1 | Local X/Y and radial speed in up to three slots per radar. |
| Microphone → ADC and DMA | Local RMS, calibration thresholds and event transitions. |
| PN532 → SPI3 | Tag presence and UID. A presented tag can be associated with a nearby track. |
| STM32 → ESP32 → Firebase | FMR-UART framing and BLE forwarding where needed. Base A writes telemetry and reports command outcomes. |
| Firebase → decision engine → React | Shared tracking, incident state, device health and confirmations. |

| Base electronics | Node electronics |
|---|---|
| ![Assembled sensing base electronics](../assets/base-electronics.png) | ![Assembled optical perimeter node electronics](../assets/node-electronics.png) |

The prototype was integrated by Ricardo Morán Ávila, Miguel Gómez Carmona and Felipe Gutiérrez Herrera. The PCB and mechanical work shown in the photographs is credited to Felipe Gutiérrez Herrera. The ESP32 gateway and node firmware work is credited to Miguel Gómez Carmona. [Communications](communication-protocols.md) · [Decision engine and application](application-and-decision-engine.md)
