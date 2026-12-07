# iOS Integration

| Source | Role |
| --- | --- |
| [main.jsx](main.jsx) | React entry point that wires the authenticated application and live Firebase data into the Capacitor build |
| [nativeIncidentAlerts.js](nativeIncidentAlerts.js) | iOS platform and permission checks, incident deduplication, and native local notification scheduling |
| [ios-layout.css](ios-layout.css) | WebView layout adjustments and safe-area spacing |

The Full V7 iOS build uses Capacitor 8, the Capacitor Local Notifications plugin, React, and the same FMR web interface. Live incidents can generate local notifications while the app is active. Background remote push delivery is outside the implementation shown. Xcode signing, Firebase deployment settings, and native build dependencies are managed in the original project.
