# React Interface

| Source | Role |
| --- | --- |
| [RealApp.jsx](RealApp.jsx) | Authenticated views, radar and identity presentation, map controls, and operator actions |
| [MapView.jsx](MapView.jsx) | SVG perimeter, radar fields, track and identity markers, device overlays, and interactive beam controls |
| [NotificationCenter.jsx](NotificationCenter.jsx) | Notification settings, operator actions, and incident history |
| [useFirebaseDevices.js](useFirebaseDevices.js) | Auth-dependent Realtime Database subscriptions and live device state |
| [firebaseOperations.js](firebaseOperations.js) | Request validation, command creation, and operator writes |
| [deviceTelemetry.js](deviceTelemetry.js), [beamTopology.js](beamTopology.js) | Device freshness, readiness and beam state, and the three directed optical links |
| [commandFeedback.js](commandFeedback.js), [useCommandFeedback.js](useCommandFeedback.js) | Time-limited UI feedback for pending, confirmed, and failed commands |

The original web client uses React 19, Vite 7, the Firebase JS SDK 13, and Lucide. The excerpt set references deployment configuration, styles, assets, access policy, and [tracking](../../tracking/) modules from the original build. Coordinating optical endpoints is the responsibility of Base A. The interface displays and submits the documented requests.
