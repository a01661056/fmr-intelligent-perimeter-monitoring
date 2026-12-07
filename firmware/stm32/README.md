# Real-Time Embedded Firmware

These Base A source excerpts show application-level logic from the Full V7 STM32WBA54 firmware. Base B follows the same task and acquisition architecture, with a different base identity and microphone module. The excerpts reference hardware handles, project headers, and code outside this portfolio and are provided for reading. The original STM32CubeIDE project is required to build and deploy firmware.

| Source excerpt | What to inspect |
|---|---|
| [app_freertos.c](app_freertos.c) | Project-written radar task body with ISR notifications and a blocking wait for incoming bytes. |
| [main.c](main.c) | The interrupt-side radar byte queue, sign-and-magnitude decoding, three target slots, and calculation of radial range. Radial speed remains a sensor measurement. |
| [fmr_audio.c](fmr_audio.c) | DMA buffer phase checks, coherent half-buffer copying, completion callbacks, and notification of AudioTask. |
| [fmr_acoustic.c](fmr_acoustic.c) | Integer RMS, median and MAD rejection rules, calibrated thresholds, and the timed event state transitions. |
| [fmr_nfc.c](fmr_nfc.c) | PN532 SPI transactions, passive-target polling, UID extraction, and cycling of the RF field to check continued presence. |
| [fmr_uart_protocol.c](fmr_uart_protocol.c) | CRC-8/ATM and the command-result cache and message builders. |

The final configuration enables FreeRTOS preemption and time slicing. Radar runs above normal priority, audio and communications run at normal priority, NFC runs below normal, and diagnostics run at low priority. ADC timing comes from TIM2 at 8 kHz. DMA acquisition proceeds independently of the scheduler, and callbacks hand data availability to the audio task. The firmware uses distinct diagnostic, radar, and interprocessor UART paths.

The two Cube project excerpts are drawn from FMR user-code sections and retain their original source notices. The generated task declarations, initialization and wrappers are omitted. The source project used STM32CubeMX 6.18.1 with STM32CubeWBA 1.10.0 and X-CUBE-FREERTOS 1.6.0.

![Data flow between the firmware tasks and peripherals](../../assets/freertos-data-flow.png)
