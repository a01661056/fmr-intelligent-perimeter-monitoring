# Radar Fusion and Tracking

Run with Node.js 22 or later:

    npm test

No dependencies, network connection, Firebase instance, or physical devices are needed. The tests use synthetic coordinates, timestamps and tag fixtures. They exercise coordinate rotation, radar-frame conversion, one-to-one fusion and ambiguity, slot handoff, crossing tracks, short-term recovery, NFC conflict handling, and perimeter boundaries. These are software checks.

| File | Scope |
|---|---|
| [radarTracking.js](radarTracking.js) | Full V7 implementation of matching, fusion, prediction, and track management. |
| [baseTelemetry.js](baseTelemetry.js) | Frame conversion and coordinate transforms. The upstream sensor health and timestamp validation are omitted from this excerpt. |
| [liveNfc.js](liveNfc.js) | Full V7 NFC association, with the fallback display string translated. |
| [perimeterGeometry.js](perimeterGeometry.js) | Full V7 triangle and boundary-inclusive cross-product test. |
| [trackingConfig.js](trackingConfig.js), [data.js](data.js), [realModels.js](realModels.js) | Selected configuration, geometry and validation dependencies. The display and error strings used here are translated. |
| [baseMonitoring.test.js](baseMonitoring.test.js) | Eight selected Full V7 cases and two focused tests for the extracted interface. |

## Matching and tracking details

The association solver enumerates feasible one-to-one assignments, maximizing cardinality before minimizing cost. A pair is considered certain only if it appears in every equal-cardinality solution within the relevant cost margin. For radar fusion the cost is distance in meters plus 0.12 times the lag normalized by the time gate. The default ambiguity margin is 0.12 in that cost. The weight of an observation is 1 / (1 + age_ms / 250), measured relative to the latest observation in the pair. The fused observation keeps each contributing point and its radial speed.

For tracking, distance from the previous position must pass a speed-dependent gate, and matching minimizes distance from the predicted position. The gate begins at 0.65 m and expands using 2.2 m/s. Its age term is capped at 0.6 s for hidden tracks. Velocity is estimated from consecutive accepted positions, capped at 3 m/s before smoothing, and blended using 35% prior and 65% new velocity. A hidden-track penalty makes an otherwise equivalent visible track preferable. A track can vanish briefly without immediately losing its identifier. A detection in an ambiguous track assignment does not create a new track during that update.

NFC association uses the calibrated reader pose if set and the base pose otherwise. It requires an observation no older than 550 ms, an unambiguous nearest candidate, and a unique tag-to-profile link. The default ambiguity margin is 0.25 m. Pending reads can outlive removal of the card until the deadline. Identification, permission, and location are evaluated independently by the full system.

These settings describe the source defaults and logic. An active deployment can consume shared overrides. The footage does not establish the exact configuration used in each recorded take.
