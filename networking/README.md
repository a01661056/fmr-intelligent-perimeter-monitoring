# Industrial Network Design for FMR

A complementary Cisco Packet Tracer case study for connecting a perimeter gateway, a wired supervision station, and wireless clients in a proposed industrial facility.

![Original Cisco Packet Tracer topology showing the wired and wireless LANs, serial transit, and simulated external server](assets/logical-topology.png)

*Original logical topology from the final DHCP scenario. The server labeled “Firebase” in the drawing supplies DHCP and a generic HTTP test page.*

## Project Overview

The physical FMR prototype uses UART within each sensing base, BLE from Base A to Base B and the three nodes, and Wi-Fi with HTTPS/TLS from Base A to Firebase. The separate networking project explored where a plant would place the equipment and how its IP network would connect the gateway, monitoring PC, mobile clients, and an upstream service. The simulation used stand-in devices and modeled network reachability.

## Design Objectives

- Allocate separate address ranges for the wired station, Wi-Fi clients, router transit, and simulated WAN.
- Route between the wired and wireless LANs and obtain the upstream address dynamically.
- Verify that both LANs can reach an external service and that the edge router translates the sessions.
- Provide editable topology and original evidence for reviewing the design.

## My Contributions

- Designed and simulated the complementary FMR network, including the addressing plan, routed interconnect, and placement of the FMR gateway and monitoring clients.

The final report credits all three team members. This section records Ricardo's contribution without assigning exclusive ownership of individual router or switch configurations.

## Network Architecture

| Layer | Packet Tracer implementation |
| --- | --- |
| WIRED | Cisco 2901 router and Catalyst 2960 switch for the PC supervision LAN and simulated uplink |
| WIRELESS | Cisco 2901 router, Catalyst 2960 switch, and AccessPoint-PT-N representing the Linksys E2500 access point |
| Clients | PC-PT as the React supervision station, MCU-PT as Base A, and three smartphones on Wi-Fi |
| Transit and upstream | Serial DCE/DTE link between routers and a directly connected Server-PT offering DHCP and HTTP |

The physical layout separates the communications rack, supervision station, and plant floor. The factory proposal and the rack below are layouts from the project. The simulator uses its own Cisco device models.

<table>
  <tr><th>Proposed equipment placement</th><th>Simulated communications rack</th></tr>
  <tr>
    <td width="63%"><img src="assets/physical-layout.png" alt="Original factory layout locating the network rack, monitoring station, and FMR perimeter"></td>
    <td width="37%"><img src="assets/simulated-rack.png" alt="Packet Tracer physical rack with two routers and two switches"></td>
  </tr>
</table>

## Technology Stack

Cisco Packet Tracer 9.0.1, Cisco IOS-style configuration, Ethernet switching, Wi-Fi, serial router transit, IPv4 VLSM, static routing, DHCP, and NAT overload/PAT. Validation used ICMP, browser HTTP, interface and routing tables, and the NAT translation table.

## Addressing and Segmentation

| Segment | Prefix | Key assignments |
| --- | --- | --- |
| Wireless LAN | `192.168.0.0/25` | Gateway `.1`, AP `.2`, Base A `.3`, switch management `.4`, smartphones `.10`–`.12` |
| Wired LAN | `192.168.0.128/29` | Gateway `.129`, PC `.130`, switch management `.131` |
| Router transit | `192.168.0.136/30` | WIRED `.137`, WIRELESS `.138` |
| Simulated WAN | `203.0.113.0/30` | Server `.1`, WIRED WAN interface `.2` via DHCP |

VLSM sizes the two LANs differently and uses a /30 for the point-to-point link. The switches use VLAN 1 management interfaces. The primary segmentation is by routed subnet. The WAN uses an address block reserved for documentation.

## Routing, DHCP, and PAT

- WIRED reaches the wireless LAN through `192.168.0.138`. WIRELESS reaches the wired LAN and forwards default traffic through `192.168.0.137`.
- The simulated server provides the single WAN lease. WIRED's G0/0 receives `203.0.113.2/30` and a default route via the server at `203.0.113.1`.
- WIRED marks the wired LAN and serial interface as NAT inside and the WAN as NAT outside. A standard ACL selects the two private LANs for translation. PAT distinguishes their external sessions by ports. The ACL shown serves NAT matching.

<table>
  <tr><th>DHCP lease on WIRED G0/0</th><th>WIRED routing table</th></tr>
  <tr>
    <td width="50%"><img src="assets/wan-dhcp.png" alt="WIRED interface status showing the WAN address learned by DHCP"></td>
    <td width="50%"><img src="assets/wired-routes.png" alt="WIRED routing table with a static route to the wireless LAN and a DHCP-derived WAN default route"></td>
  </tr>
</table>

## Connectivity and Functional Validation

| Original exercise | Recorded observation |
| --- | --- |
| WIRED to the peer serial interface | Five replies from five ICMP requests |
| Supervision PC to the wireless gateway, Base A model, and a wireless client | Four ICMP replies from each endpoint |
| Supervision PC to the simulated external server | Four ICMP replies |
| PC and smartphone to the simulated HTTP server | Both loaded the generic test page |
| Router translation table after HTTP requests | Two TCP sessions, from the PC and a smartphone, shared the WAN address through PAT |

<table>
  <tr><th>Serial transit ICMP</th><th>PC to Base A model</th></tr>
  <tr>
    <td width="50%"><img src="assets/serial-icmp.png" alt="Original Cisco IOS ping showing five replies on the router serial link"></td>
    <td width="50%"><img src="assets/base-a-icmp.png" alt="Original Packet Tracer PC console showing four replies from simulated Base A"></td>
  </tr>
  <tr><th>Smartphone HTTP</th><th>Concurrent PAT translations</th></tr>
  <tr>
    <td width="50%"><img src="assets/phone-http.png" alt="Original simulated smartphone browser displaying the external HTTP test page"></td>
    <td width="50%"><img src="assets/pat-translations.png" alt="Original IOS translation table showing the PC and smartphone using one WAN IP with different ports"></td>
  </tr>
</table>

## Simulation File

[Download the sanitized Packet Tracer scenario](simulation/FMR_Industrial_Network.pkt). It is derived from the final DHCP submission saved with Packet Tracer **9.0.1.0858**. The public copy was opened in Packet Tracer 9.0.1 to verify the editable topology. The public copy uses the fictitious `FMR-LAB` WLAN and a simulation-only key. Local paths, saved profile and service credentials, and recent-file entries were removed. The routed addresses and topology come from the submitted scenario.

1. Open the `.pkt` in Cisco Packet Tracer 9.0.1 or a compatible version. Start in **Realtime** and let the links and DHCP settle.
2. In the PC command prompt, use `ping 192.168.0.1`, `ping 192.168.0.3`, and `ping 203.0.113.1`.
3. From the PC and a smartphone, open `http://203.0.113.1` inside Packet Tracer.
4. On WIRED, use `show ip interface brief`, `show ip route`, and `show ip nat translations` to inspect the lease, routes, and translations.
5. In **Simulation**, filter for ARP, ICMP, DHCP, or HTTP to examine the sequence of packets.

The figures record results from the original submission. The Packet Tracer file uses documentation and private IPv4 address ranges for the lab.

## Limits

The simulation evaluated connectivity to a generic upstream service. It did not run React or Firebase, emulate radar processing or BLE, validate industrial availability, or test the projected client capacity. Base B and the three nodes remain part of the separate physical FMR architecture. The commercial plant equipment and ISP were proposed deployment choices.

## Team and Attribution

- **Ricardo Morán Ávila** - Complementary network design and simulation, and FMR integration.
- **Miguel Gómez Carmona** and **Felipe Gutiérrez Herrera** - Co-authors of the networking project report and members of the team that documented and demonstrated the case study.
