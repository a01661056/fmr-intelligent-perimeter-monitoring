# Application and Decision Engine

The Node.js worker runs independently of the React client. It uses a renewable Firebase lease to coordinate leadership. Incoming device snapshots are validated for freshness before radar processing. New frame signatures trigger tracking updates, while current identities and operator policies feed incident evaluation. The worker publishes shared tracks and incident state for the client, records command outcomes, and keeps active conditions from repeatedly opening equivalent incidents.

| Trigger | Category |
|---|---|
| Unidentified detection outside or inside the protected zone | P01 · Unidentified on the map / P02 · Unidentified inside |
| Identified person inside the zone | P03 · Access denied / P04 · Access granted |
| Validated acoustic event | P05 · Acoustic event |
| Operator mode request | P06 · Lockdown / P07 · Release |
| Optical beam interruption reported by the receiver | P08 · Beam interruption |

Priority is evaluated independently for each node. The order in Full V7 is P06, P03, P08, P02, P05, P07, P04, and P01. When a dominant pattern ends, remaining active incidents are reconsidered before returning to manual output. The optical receiver can detect a break autonomously. The system correlates node reports with incident state and distinguishes restoration from a confirmed intentional shutdown.

React provides the live map, device status, identity and access views, and incident controls. The standalone Capacitor iOS build wraps the same interface and supports local alerts for events received while the app is active. Hardware execution and remote incident evaluation continue at the gateway and worker when the interface closes.

| Live map on iOS | Notification settings on iOS |
|---|---|
| ![FMR application map on iOS](../assets/ios-map.png) | ![FMR notification settings on iOS](../assets/ios-notifications.png) |

![Tracks and optical links in the digital perimeter view](../assets/digital-perimeter.png)

![Perimeter event categories from the project presentation](../assets/notification-categories.png)
