# Perimeter Nodes

The three ESP32-C3 nodes share one firmware implementation. The Full V7 source selects each node identity and its calibrated parameters through `NODE_ID`. [Shared node source excerpts](perimeter-node.excerpt.cpp)

- ADC samples pass through the LDR filter, hysteresis, and temporal validation. A node can open and close its own P08 incident using a boot ID and beam sequence.
- Laser output, RGB PWM, and buzzer tone are serviced locally. The output arbiter considers physical notification priority and finite sound duration.
- The NimBLE peripheral advertises its capability and sends state, incidents, and command outcomes. Disconnect cleanup resets transport state while the local detector and actuator loop continue.
- Base A coordinates incoming beam validity through D6 and D7. The incoming LDR measures the preceding node's laser. Changing the local laser GPIO only affects the outgoing beam.

The excerpts reference the original Arduino-ESP32 project, NimBLE-Arduino, FreeRTOS queues, and Preferences/NVS. The [platform guide](../README.md) identifies the documented versions.
