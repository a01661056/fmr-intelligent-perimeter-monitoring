# Decision Engine

The persistent Node.js worker evaluates live state independently of the client and uses a Firebase Realtime Database transaction to acquire or renew a lease. Only the current healthy leader can dispatch eligible commands from the outbox. Lease checks, command expiry, and physical reports are separate from the decision to open an incident.

| Source | Role |
| --- | --- |
| [run.mjs](run.mjs) | Firebase Admin SDK entry point, stream subscriptions, time offset, lease renewal, outbox dispatch, and health endpoint |
| [notificationEngine.js](notificationEngine.js) | Track and permission evaluation, incident lifecycle, idempotent operator requests, and Lockdown and Release transitions |
| [notificationCatalog.js](notificationCatalog.js) | Eight categories and their scope, priority, colors, and sound sequences |
| [beamIncidents.js](beamIncidents.js) | Correlation and resolution of optical incidents, including autonomous P08 and the receiver's laser-off confirmation |
| [hardware.js](hardware.js) | Per-node arbitration, suppression of duplicate patterns, elapsed-duration and command reconciliation, and recalibration gating |
| [pushPayload.js](pushPayload.js) | Notification payload construction for a future sender. This selection includes no APNs transport. |

The worker references Node.js 24, Firebase Admin SDK 14.5.1, the original access policy and telemetry adapters, and the perception modules already represented in [tracking](../../tracking/). Firebase URL, project selection, and credentials come from the original deployment's environment. This selection is for source review.
