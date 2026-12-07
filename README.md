# FMR - Force Monitored Recognition

Distributed real-time perimeter monitoring prototype with dual-radar tracking, multisensor integration, embedded firmware, and event-driven alerts.

**Demonstration:** [Watch on YouTube](https://youtu.be/bsvVdBmCCXI) · [Final Project Presentation (Spanish)](media/FMR_Final_Presentation.pdf) · [Original Demo Video (MP4)](https://github.com/a01661056/fmr-intelligent-perimeter-monitoring/releases/download/v1.0.0/FMR_Demo.mp4)

FMR was developed by a three-person team at Tecnológico de Monterrey, Campus Ciudad de México, for TE2004B in 2026. It detects and tracks people, associates presented NFC credentials with nearby trajectories, and evaluates events around a monitored perimeter. It is an experimental monitoring prototype. It does not constitute a certified industrial safety system.

## Project Highlights

| System | Experimental results |
|---|---|
| **5** physical units · **7** microcontrollers | **82** valid experimental runs · **18,717** recorded radar frames |
| **8** notification categories | **23.03 cm** single-radar static spatial RMSE |
| **54.21 m²** theoretical combined radar coverage | Modeled overlap of two nominal radar sectors |

![Assembled FMR prototype with two sensing bases and three perimeter nodes](assets/general_FMR.png)

## My Contributions

- Developed the STM32WBA54 firmware for both bases and organized the FreeRTOS tasks for radar, audio, NFC, communication, and diagnostics.
- Implemented radar acquisition and parsing, timer-triggered ADC and DMA audio processing, UART telemetry, and the SPI-based PN532 integration. Designed the FMR communication protocols.
- Implemented radar detection-level fusion, spatiotemporal data association, multi-object tracking, motion prediction, short-term track recovery, and NFC-to-track association.
- Developed the Node.js decision engine, event prioritization and notification handling, Firebase integration, React application, and Capacitor packaging for iOS.
- Designed and ran radar characterization and integration tests, analyzed spatial error and signal statistics, evaluated Kalman filtering offline, and coordinated system integration across the team.
- Designed and simulated an industrial network for FMR using IPv4 subnetting, static routing, DHCP, and PAT.

## System Architecture

| Layer | Implementation |
|---|---|
| Sensing | Two bases, each with an STM32WBA54, an ESP32-C3, an LD2450 radar, a PN532 NFC reader, and a microphone. Base A uses MAX4466 and Base B uses MAX9814. |
| Perimeter | Three ESP32-C3 nodes with optical emitters and LDR receivers, RGB LEDs, and buzzers. The 2 m equilateral perimeter encloses about 1.73 m². |
| Gateway | The ESP32-C3 in Base A connects over BLE to Base B and all three nodes. It bridges telemetry and command results to Firebase Realtime Database over HTTPS/TLS. |
| Decisions and clients | A persistent Node.js worker evaluates shared system state and incidents. React provides live visualization on the web and is packaged for iOS with Capacitor. |

The system has **five physical units and seven microcontrollers**. Each radar reports up to three detection slots. Overlapping fields of view support shared-frame association and handoff. Audio provides acoustic events, NFC provides presented credentials, and the optical receivers monitor the perimeter edges. [System architecture](docs/system-architecture.md)

<table>
  <tr><th>System layout</th><th>Base A hardware architecture</th></tr>
  <tr>
    <td width="48%"><img src="assets/system-architecture.png" alt="FMR sensing bases and optical-node geometry"></td>
    <td width="52%"><img src="assets/base-hardware.png" alt="Base A sensor interfaces, STM32, and ESP32 gateway"></td>
  </tr>
</table>

## Technology Stack

| Area | Technologies |
|---|---|
| Embedded and real-time | STM32WBA54, ESP32-C3, C and C++, FreeRTOS, CMSIS-RTOS2 |
| Sensors and interfaces | LD2450 radar, PN532 NFC, MAX4466 and MAX9814 microphones, optical emitters and LDRs, UART, SPI3, timer-triggered ADC and DMA |
| Communications | FMR-UART v2, FMR-BLE, BLE GATT, Wi-Fi, HTTPS/TLS |
| Application and services | JavaScript, Node.js, Firebase Realtime Database, React, Vite, Capacitor, Xcode |
| Engineering and validation | STM32CubeIDE, Arduino ESP32, EasyEDA Pro, Python, NumPy, and Matplotlib |
| Complementary network design | Cisco Packet Tracer, IPv4 VLSM, Ethernet, Wi-Fi, serial routing, DHCP, and NAT/PAT |

## Real-Time Embedded Firmware

The radar uses USART1. An interrupt queues received bytes and signals the radar task. The task validates LD2450 frames and decodes signed position and radial-speed fields. USART2 carries FMR telemetry and commands between each STM32 and its ESP32. The PN532 uses SPI3. TIM2 triggers the microphone ADC, and DMA callbacks notify the audio task when blocks are ready.

| Priority | Tasks |
|---|---|
| Above normal | Radar acquisition |
| Normal | Audio processing, communication, and default task |
| Below normal | NFC polling |
| Low | Diagnostics |

The final firmware enables preemption and time slicing. The priorities are taken from the final Base A task attributes. The excerpts illustrate task scheduling and event-driven acquisition. [STM32 source excerpts](firmware/stm32/)

The [ESP32 source selections](firmware/esp32/) cover [Base A gateway](firmware/esp32/base-a/README.md), [Base B bridge](firmware/esp32/base-b/README.md), and [shared node firmware](firmware/esp32/perimeter-nodes/README.md). They show UART validation, BLE transport, Firebase over TLS, and local beam and actuator logic. Miguel Gómez Carmona implemented the ESP32 communication paths and node firmware.

<table>
  <tr><th>Base electronics</th><th>Node electronics</th></tr>
  <tr>
    <td width="50%"><img src="assets/base-electronics.png" alt="Assembled printed circuit board inside a sensing base"></td>
    <td width="50%"><img src="assets/node-electronics.png" alt="Manually assembled perimeter-node electronics on a perforated board"></td>
  </tr>
</table>

![FreeRTOS task and peripheral data flow](assets/freertos-data-flow.png)

## Digital Signal Processing

The microphone is sampled at **8 kHz**. The firmware computes AC RMS as the square root of the mean square minus the squared mean, removing the DC contribution. The result is expressed in ADC counts. The detector uses 100 ms windows, calibrates with 200 ms windows, and reports a one-second RMS summary.

Calibration uses the median and median absolute deviation (MAD) to filter ambient windows. High and low thresholds are derived from the accepted ambient RMS using factors of 2.0 and 1.5. The detector requires five consecutive above-threshold windows to open an event and ten consecutive below-threshold windows to close it. This combines amplitude hysteresis with persistence in time.

Radar analysis examined spatial RMSE, systematic bias, variance, and empirical error distributions. Gaussian curves are reference overlays. Kalman filtering was evaluated offline with held-out data and was omitted from the final tracking pipeline. [Experimental validation](validation/)

## Radar Fusion and Multi-Object Tracking

![Nominal radar overlap and the optical perimeter](assets/radar-coverage.png)

1. **Project into a common frame.** Convert local X/Y millimeters to meters, rotate by the calibrated heading, and translate by the base position.
2. **Gate and assign.** Heuristic detection-level fusion uses spatiotemporal data association. Candidate pairs must pass spatial and temporal gates. The solver maximizes one-to-one matches, then minimizes distance plus a normalized time-offset penalty. Only pairs shared by competing assignments within the cost margin are fused.
3. **Fuse accepted detections.** Positions are averaged with weights inversely related to their age relative to the newest report. A confident pair becomes one observation. Unmatched observations remain available, including ambiguous observations that can still yield duplicates.
4. **Maintain tracks.** A constant-velocity prediction uses up to 0.6 s of extrapolation. Observed displacement updates a smoothed velocity. The tracker assigns sequential IDs independent of sensor slots. Short-term track recovery can preserve the ID and identity when a hidden trajectory is reacquired within its retention and distance gates.
5. **Associate identity and evaluate the perimeter.** Proximity-based NFC-to-track association requires a unique linked profile and a recent, unambiguous trajectory near the reader. A presentation can remain pending until an eligible track appears. The signs of three edge cross products determine whether the position is inside or on the triangular boundary.

| Setting | Code default | Configurable range |
|---|---:|---:|
| Maximum radar fusion distance | 1.0 m | 0.10–1.50 m |
| Maximum radar time offset | 500 ms | 100–1,200 ms |
| Track retention | 5 s | 1–30 s |
| Maximum distance to NFC reader | 1.5 m | 0.10–3.00 m |
| NFC association window | 15 s | 0.20–30 s |

These are defaults and valid ranges from the source. Shared calibration can override them. The final demonstration footage does not establish the active settings for each take. [Tracking source and synthetic tests](tracking/)

## Run the Tracking Tests

From the repository root, run the following with Node.js 22 or later and npm. The suite uses synthetic radar and NFC fixtures and requires no dependency installation, network, hardware, or Firebase.

```sh
cd tracking
npm test
```

The ten tests cover coordinate transforms, fusion gates and ambiguous assignments, track continuity and recovery, NFC association and conflicts, radar-frame validity, and perimeter boundaries.

## Communication Protocols

FMR-UART v2 defines ASCII framing, CRC-8/ATM, command identifiers, and execution results. FMR-BLE carries fragmented UART traffic between the bases and uses separate GATT messages for node coordination. The gateway distinguishes transport receipt from command execution and uses receiver status to confirm coordinated optical changes. I designed the protocols and implemented the STM32 side. Miguel Gómez Carmona implemented ESP32 communications and the node firmware. [Communication protocols](docs/communication-protocols.md)

## Decision Engine and Application

The Node.js worker evaluates radar, identity, optical, acoustic, and operator events against shared Firebase state. The eight notification categories cover four presence/access conditions, acoustic events, optical beam interruptions, and the operator-initiated Lockdown and Release modes. Priority is evaluated for each node so a lower-priority incident can remain active while a higher-priority pattern takes precedence.

React presents live tracks, device health, incidents, and command confirmation. Capacitor packages the same interface for iOS, including local alerts while the application is active. [Decision engine and application](docs/application-and-decision-engine.md)

Selected original implementations are available for the [Node.js decision engine](application/decision-engine/), [React interface](application/react/), and [Capacitor iOS integration](application/ios/).

<table>
  <tr><th>Shared web and iOS map</th><th>Map on iOS</th><th>Notification controls on iOS</th></tr>
  <tr>
    <td width="50%"><img src="assets/digital-perimeter.png" alt="Shared React interface with tracks and optical links in the digital perimeter"></td>
    <td width="25%"><img src="assets/ios-map.png" alt="Live map running on iOS"></td>
    <td width="25%"><img src="assets/ios-notifications.png" alt="Notification settings running on iOS"></td>
  </tr>
</table>

## Complementary Industrial Network Design

I designed and simulated an industrial IP network for integrating FMR's Wi-Fi gateway with a wired supervision station, mobile clients, and a simulated upstream service. The Cisco Packet Tracer case study demonstrates IPv4 VLSM, Ethernet and Wi-Fi, static routing over a serial interconnect, DHCP on the WAN, and NAT/PAT. The simulated server supported connectivity tests. The physical prototype uses its separate BLE and Firebase communications architecture.

<p align="center">
  <a href="networking/assets/logical-topology.png"><img src="networking/assets/logical-topology.png" width="650" alt="Original Cisco Packet Tracer topology with wired and wireless LANs, router serial transit, and a simulated DHCP and HTTP server"></a>
</p>

[Network case study, evidence, and Packet Tracer scenario](networking/)

## Experimental Validation

| Metric | Result |
|---|---:|
| Completed radar characterization tests | 26 |
| Valid runs | 82 |
| Recorded radar frames | 18,717 |
| Data rows | 56,151 |
| Static spatial RMSE, one radar | 23.03 cm |
| Theoretical combined radar coverage | 54.21 m² |

With one radar, the expected target count was reported for **100%** of recorded time in individual static and dynamic runs, **57.73%** in two-person parallel runs, **62.40%** in two-person crossing runs, and **60.07%** across the two-person runs. These values describe time with the expected count. Pauses, staggered entry, and the absence of synchronized occupancy ground truth limit their interpretation. The static RMSE characterizes one radar and does not measure fused tracking error.

<table>
  <tr><th>Spatial RMSE by reference position</th><th>Held-out static Kalman comparison</th></tr>
  <tr>
    <td width="42%"><img src="assets/spatial-rmse.svg" alt="Heatmap of single-radar static XY RMSE by reference position"></td>
    <td width="58%"><img src="assets/kalman-comparison.svg" alt="Held-out static Kalman results compared with the raw radar baselines"></td>
  </tr>
</table>

**Lateral error distribution (X)**

<p align="center">
  <a href="assets/static-x-error-presentation.png"><img src="assets/static-x-error-presentation.png" width="460" alt="Static X-error histogram and Gaussian reference from the final presentation"></a>
</p>

**Forward error distribution (Y)**

<p align="center">
  <a href="assets/static-y-error-presentation.png"><img src="assets/static-y-error-presentation.png" width="460" alt="Static Y-error histogram and Gaussian reference from the final presentation"></a>
</p>

The coverage figure is the geometric union of two nominal radar sectors. Functional tests reported by the team exercised access decisions, acoustic alerts, optical interruptions, simultaneous detections, and operator modes. The held-out Kalman evaluation did not improve accepted-observation static RMSE over the raw radar baseline. [Methods, figures, and validation limits](validation/)

## Engineering Challenges and Trade-offs

- **Gateway memory:** Coexisting BLE links and HTTPS/TLS on the ESP32-C3 required memory and buffering trade-offs. This was gateway firmware work within the team integration.
- **Ambiguous detections:** Conservative association avoids forced matches, sometimes at the cost of briefly hidden tracks or separate observations.
- **Concurrent alerts:** Per-node priority arbitration separates an active incident from the output pattern currently shown by the node.
- **NFC reliability and optical alignment:** Both STM32 bases moved to SPI for PN532 communication. Optical reception depended on mounting and alignment, and the perimeter was shortened during integration.

## Limitations and Future Work

Crossing trajectories remain ambiguous. Radar measurements exhibit position-dependent bias, and the project does not include a validated spatial calibration model. Track recovery is heuristic and can create a new ID after a long gap or a large displacement. Optical links depend on alignment and ambient conditions.

Future research could evaluate spatial calibration, probabilistic sensor fusion, state estimation, more advanced tracking, and additional sensing units. These are directions for extending the prototype.

## Repository Guide

| Directory | Contents |
|---|---|
| [assets](assets/) | Existing project photographs, extracted figure panels, and experimental graphics |
| [firmware/stm32](firmware/stm32/) | STM32WBA54 source excerpts for FreeRTOS, radar, audio, NFC, and UART |
| [firmware/esp32](firmware/esp32/) | ESP32-C3 source selections for the two bases and three perimeter nodes |
| [application](application/) | Original decision engine, React, and Capacitor iOS source selections |
| [networking](networking/) | Industrial network case study, original evidence, and Packet Tracer scenario |
| [tracking](tracking/) | Selected V7 perception code and runnable synthetic verification |
| [docs](docs/) | Architecture, communications, and decision engine notes |
| [validation](validation/) | Experimental methods, results, and interpretation |
| [media](media/) | Final project presentation and demo video |

## Team and Attribution

- **Ricardo Morán Ávila** - STM32 firmware and FreeRTOS, protocol design, system architecture, radar characterization and signal analysis, application and decision engine, integration and coordination.
- **Miguel Gómez Carmona** - ESP32 communications, protocol implementation on the ESP32 side, and sensor and actuator firmware for the three nodes.
- **Felipe Gutiérrez Herrera** - PCB design and fabrication preparation, electronics assembly, mechanical design and integration, and current measurements.

The team integrated and demonstrated the full system.
