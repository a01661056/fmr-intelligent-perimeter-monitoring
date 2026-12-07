# Base A Gateway

Base A receives its own STM32 telemetry over UART. As the BLE central, it handles the Base B peripheral link alongside three independently managed node sessions. It acts as the Wi-Fi gateway for both bases and the perimeter.

| Selected file | What to inspect |
| --- | --- |
| [gateway.excerpt.cpp](gateway.excerpt.cpp) | Wi-Fi association and recovery, reuse of the verified TLS connection, authenticated Firebase REST dispatch, response draining, GATT job queueing, and reporting command results |
| [base-telemetry.excerpt.cpp](base-telemetry.excerpt.cpp) | UART receive task and validation, the NVS command journal, versioned Firebase telemetry publication, and integration of the Base B link |
| [fmr_uart.h](fmr_uart.h) | Shared streaming UART codec, CRC-8/ATM, and validation. The Base B copy is byte-identical in Full V7. |
| [fmr_transport.h](fmr_transport.h) | Reassembly of interleaved BLE fragments with bounded slots and expiry |
| [ble_discovery.h](ble_discovery.h) | Scheduling connections and distinguishing Base B from the three perimeter nodes |
| [fmr_beam_v2.h](fmr_beam_v2.h), [fmr_beam_link_v21.h](fmr_beam_link_v21.h) | Beam-event and D6/D7 message representation and validation |
| [fmr_beam_link_runtime.h](fmr_beam_link_runtime.h) | Emitter and receiver coordination, freshness gates, retry and recovery, and atomic Firebase publication of terminal state |

The TLS and BLE work share a resource-constrained ESP32-C3. Wi-Fi requests run separately from BLE writes. The gateway reuses the secure socket and drains bodies that it does not need to store. A transport callback may complete before the hardware operation is confirmed. The laser coordinator waits for the appropriate receiver and emitter state before publishing completion.

The source excerpts refer to the external Full V7 headers, CA trust material, and deployment settings. They contain no local secrets file or service account. See the [ESP32 dependency summary](../README.md).
