# relay.md

## 2p2 Relay Program

Version: Draft 1

Status: Planned

---

# Purpose

Relay Program is a distributed traffic forwarding service built on top of the 2p2 network.

Its purpose is:

* provide resilient routing between nodes;
* allow traffic forwarding through trusted nodes;
* improve connectivity in restrictive network environments;
* create alternative routes when direct communication is unavailable;
* form the foundation for future privacy and VPN-like services.

Relay is a Program, not a core Service.

The transport layer must remain functional without Relay.

---

# Design Principles

Relay is:

* optional;
* disabled by default;
* explicitly enabled by the node owner;
* controlled by trust and reputation;
* bandwidth-limited if desired.

Relay is not intended to become an anonymous abuse network.

The primary goal is resilient communication between trusted participants.

---

# Development Stages

## Stage 1

Simple TCP Relay

Local application:

```text
Application
    ->
2p2 Node
    ->
Remote Relay Node
    ->
Destination
```

Capabilities:

* outgoing TCP connections;
* packet forwarding;
* connection teardown;
* bandwidth accounting.

No virtual network interfaces.

No operating system routing changes.

---

## Stage 2

Encrypted Relay Tunnel

Node-to-node traffic becomes encrypted.

Tunnel:

```text
Client Node
    ->
Encrypted Tunnel
    ->
Relay Node
    ->
Internet
```

Capabilities:

* encrypted relay streams;
* tunnel multiplexing;
* session management.

---

## Stage 3

Multi-Hop Relay

Traffic may traverse multiple relay nodes.

Example:

```text
Node A
    ->
Node B
    ->
Node C
    ->
Destination
```

Benefits:

* route diversity;
* fault tolerance;
* censorship resistance.

---

## Stage 4

VPN Mode

Optional system-level integration.

Possible technologies:

* TUN
* TAP
* WireGuard-compatible concepts

Capabilities:

* route selected traffic through 2p2;
* local virtual adapter;
* operating system integration.

This stage is not required for the first public release.

---

# Relay Trust Model

Relay is governed by trust.

Every node may define:

* trusted nodes;
* blocked nodes;
* maximum bandwidth;
* maximum simultaneous sessions;
* maximum session duration.

Example:

```text
Trust Level 0
No relay

Trust Level 1
Relay allowed
100 KB/s

Trust Level 2
Relay allowed
1 MB/s

Trust Level 3
Unlimited relay
```

---

# Relay Roles

A node may act as:

## Client

Consumes relay services.

## Relay

Forwards traffic.

## Exit

Provides final Internet access.

## Mixed

Client + Relay.

---

# Reputation Integration

Future versions should integrate relay behavior into reputation systems.

Possible metrics:

* uptime;
* successful relays;
* bandwidth contributed;
* protocol compliance;
* abuse reports.

Relay contribution is considered a positive network activity.

---

# Protocol Messages

Planned packet types:

```text
RELAY_OPEN
RELAY_ACCEPT
RELAY_REJECT

RELAY_DATA

RELAY_CLOSE

RELAY_PING
RELAY_PONG
```

---

# GUI Integration

Programs

```text
Chat
Mail
Seed
Museum
BLE Beacon
LAN Beacon
Relay
Marketplace
Reputation
Logs
```

Relay Program should provide:

* Start Relay
* Stop Relay
* Current Sessions
* Traffic Statistics
* Allowed Peers
* Relay Policy

---

# Logging

Normal mode:

```text
RELAY_OPEN
RELAY_CLOSE
```

Debug mode:

```text
RELAY_DATA
Bandwidth
Routing decisions
```

---

# Long-Term Vision

Relay is not merely a VPN.

Relay is the routing foundation of the 2p2 network.

The same mechanisms should eventually support:

* messaging;
* mail delivery;
* distributed services;
* marketplace traffic;
* future mobile clients;
* resilient communication paths.

The network should be able to route information even when direct connectivity is unavailable.
