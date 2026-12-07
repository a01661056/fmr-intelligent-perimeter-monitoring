# Communication Protocols

![Existing FMR hardware-to-application data flow](../assets/communications-flow.png)

**FMR-UART v2.** Each base uses USART2 at 115200 8N1 for STM32–ESP32 communication. Messages are ASCII lines framed as a dollar sign, a comma-delimited body, an asterisk, two hexadecimal CRC digits, and a newline. CRC-8/ATM uses polynomial 0x07, initial and final XOR values of zero, and no reflection. It covers the body only. The standard check input ASCII 123456789 produces F4. The receiver can discard damaged frames, and a bounded cache preserves recent command outcomes for retries in the same boot session. [CRC and command excerpts](../firmware/stm32/fmr_uart_protocol.c)

**FMR-BLE.** Base A acts as central for Base B and the three nodes. The inter-base link fragments UART frames into GATT payloads and reassembles them using frame identity and fragment position. Transport acknowledgment means a frame was received. An application ACK reports the corresponding command outcome. This distinction lets the gateway retry a missing response without claiming the MCU executed the operation.

**Optical coordination.** The gateway coordinates an emitter change with the adjacent receiver. D6 requests the receiver state and D7 reports the observed coordination state. Node events carry incident identity so retries can be correlated with a single interruption. An emitter ACK alone is insufficient to confirm the coordinated change.

Ricardo Morán Ávila designed the protocols and developed the STM32 firmware. Miguel Gómez Carmona implemented the ESP32 communication paths and perimeter-node firmware.
