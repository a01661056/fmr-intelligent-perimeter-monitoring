# FMR Decision Engine and Application

Ricardo Morán Ávila developed the application, tracking integration, and decision engine. This directory presents selected original Full V7 modules.

| Component | What to inspect |
| --- | --- |
| [Decision engine](decision-engine/) | Firebase input streams, incident lifecycle, per-node arbitration, command outbox, and leader lease |
| [React client](react/) | Live device observations, map, alert controls, and command confirmation |
| [iOS integration](ios/) | Capacitor app entry point, native local notifications, and iOS layout adaptation |
| [Tracking library](../tracking/) | Coordinate transform, fusion, tracking, NFC association, and ten standalone synthetic tests |

The source modules retain their original imports. The selection omits project-specific configuration, account policy data, deployment rules, and build projects. The [architecture notes](../docs/application-and-decision-engine.md) describe the runtime boundary.
