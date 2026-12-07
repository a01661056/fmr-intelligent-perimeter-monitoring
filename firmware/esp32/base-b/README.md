# Base B Bridge

Base B is a BLE peripheral with respect to Base A and an interprocessor bridge with respect to its own STM32. It publishes telemetry and priority events over BLE notifications and accepts command traffic over the write characteristic.

| Selected file | What to inspect |
| --- | --- |
| [uart-ble-bridge.excerpt.cpp](uart-ble-bridge.excerpt.cpp) | UART reads, telemetry snapshots, important-frame retries, incoming command forwarding, session cleanup, and BLE peripheral setup |
| [fmr_ble_bridge.h](fmr_ble_bridge.h) | Fragment representation, receiver reassembly, and transport acknowledgments |
| [Shared UART codec](../base-a/fmr_uart.h) | Frame validation and command-result parsing, used identically by both bases |

A fragment receipt and a STM32 execution report refer to different stages. Each BLE session has its own queue state. The source excerpts rely on the Arduino-ESP32 core and NimBLE-Arduino as described in the [platform guide](../README.md).
