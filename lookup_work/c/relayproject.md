# Codex Task: Relay Program MVP

## Context

Project: 2p2 nodes

Current state:

* TCP transport already exists.
* Nodes exchange packets.
* `RouteManager` exists.
* `reply_packet(node_id, packet)` is used for responses through known node routes.
* GUI has Programs/Services structure in development.
* BLE Beacon and LAN Beacon are planned as Programs.
* Relay should also become a Program.

The goal is not to build full VPN immediately.

The goal is to implement the first safe relay layer that can later evolve into VPN-like routing.

---

# General Goal

Implement Relay Program MVP.

Relay MVP should allow one 2p2 node to ask another trusted node to open a TCP connection to a destination and forward byte streams through 2p2 packets.

Initial topology:

```text
Local app
    ->
Local 2p2 node
    ->
Remote relay node
    ->
TCP destination
```

For the first stage, no TUN/TAP driver, no system-wide routing, no OS-level VPN.

---

# Stage 0: Documentation and Skeleton

Create:

```text
relay.h
relay.cpp
relay.md
```

If `relay.md` already exists, update it without destroying previous conceptual sections.

Add Relay Program to project structure, but keep it disabled by default.

Relay must not affect normal node startup unless explicitly enabled.

Required public API draft:

```cpp
class RelayService {
public:
    void start();
    void stop();

    bool is_running() const;

    void enable_exit(bool enabled);
    bool exit_enabled() const;

    void set_max_sessions(size_t n);
    void set_bandwidth_limit(size_t bytes_per_second);

    void on_packet(const Packet& p);
};
```

If current project style uses free functions instead of classes, adapt to existing style, but keep the conceptual API.

---

# Stage 1: Packet Types

Add packet types:

```text
RELAY_OPEN
RELAY_ACCEPT
RELAY_REJECT
RELAY_DATA
RELAY_CLOSE
RELAY_ERROR
```

Optional later:

```text
RELAY_PING
RELAY_PONG
RELAY_STATS
```

Minimal fields for relay packets:

```text
relay_id
source_node_id
target_node_id
destination_host
destination_port
payload
reason
timestamp
```

`relay_id` should be unique per relay session.

Recommended format:

```text
<node_id>_<timestamp>_<counter>
```

---

# Stage 2: Relay Exit Node

Implement the remote relay side first.

When a node receives `RELAY_OPEN`:

1. Check if relay exit is enabled.
2. Check whether source node is allowed.
3. Check session limit.
4. Try to open TCP connection to `destination_host:destination_port`.
5. If success:

   * create relay session;
   * send `RELAY_ACCEPT`;
   * start background reader thread from destination socket.
6. If failure:

   * send `RELAY_REJECT` or `RELAY_ERROR`.

Important:

Relay exit must be disabled by default.

No automatic open relay.

---

# Stage 3: Relay Data Forwarding

When exit node receives:

```text
RELAY_DATA
```

it writes payload bytes to the destination socket.

When destination socket produces bytes, exit node sends back:

```text
RELAY_DATA
```

to the client node with the same `relay_id`.

When either side closes:

```text
RELAY_CLOSE
```

is sent and local resources are released.

---

# Stage 4: Local Client Side

Implement client-side Relay session.

Minimal test API:

```cpp
bool relay_open(
    const std::string& relay_node_id,
    const std::string& destination_host,
    int destination_port
);
```

For the first version, it may be command-line controlled.

Example console command:

```text
relay open <relay_node_id> example.com 80
```

Then send a test HTTP request through the relay:

```text
GET / HTTP/1.0
Host: example.com

```

and print received response to console.

This is not yet SOCKS5.

This is only a raw TCP relay test.

---

# Stage 5: Local SOCKS5 Proxy

After raw relay works, implement local SOCKS5 listener.

Default:

```text
127.0.0.1:1080
```

Flow:

```text
Browser / curl
    ->
127.0.0.1:1080
    ->
Local 2p2 node
    ->
Remote relay node
    ->
Destination
```

Required SOCKS5 subset:

* no authentication;
* CONNECT command only;
* IPv4 and domain name destinations;
* no UDP ASSOCIATE in MVP.

Explicitly reject unsupported SOCKS commands.

---

# Stage 6: GUI Integration

Add Relay to Programs.

GUI page:

```text
Relay Program

[ ] Enable local SOCKS proxy
Local port: 1080

[ ] Allow this node to be relay exit
Max sessions: 5
Bandwidth limit: none / value

Trusted nodes:
    list

Active sessions:
    relay_id
    peer node
    destination
    bytes in
    bytes out
    duration

[Stop all relay sessions]
```

Do not put Relay under low-level Services.

Relay is a user-visible Program.

---

# Stage 7: Logging

Relay logs must be quiet by default.

Normal logs:

```text
[RELAY] started
[RELAY] stopped
[RELAY] open relay_id=... peer=... dst=host:port
[RELAY] close relay_id=...
[RELAY] reject reason=...
```

Debug logs only when debug mode is enabled:

```text
[RELAY DEBUG] data bytes=...
[RELAY DEBUG] socket read/write...
[RELAY DEBUG] route decision...
```

Never print full payload by default.

---

# Safety Rules

Relay must never be enabled as open public exit by accident.

Default settings:

```text
exit_enabled = false
socks_enabled = false
max_sessions = 3
bandwidth_limit = conservative
trusted_only = true
```

Reject relay requests if:

* exit is disabled;
* source node is not trusted;
* destination is invalid;
* port is blocked;
* session limit is exceeded.

Blocked ports for MVP:

```text
25
465
587
```

This avoids accidental mail abuse in early tests.

---

# Suggested Files

Possible files:

```text
relay.h
relay.cpp
relay_session.h
relay_session.cpp
socks5_proxy.h
socks5_proxy.cpp
```

If project prefers fewer files, use only:

```text
relay.h
relay.cpp
```

for MVP.

---

# Acceptance Tests

## Test 1

Two local nodes.

Node A asks Node B to open:

```text
example.com:80
```

Node A sends:

```text
GET / HTTP/1.0
Host: example.com

```

Node A receives HTTP response.

---

## Test 2

Node B has relay exit disabled.

Node A sends `RELAY_OPEN`.

Node B returns `RELAY_REJECT`.

---

## Test 3

Node B has max sessions = 1.

Node A opens first relay successfully.

Second relay is rejected.

---

## Test 4

Unsupported or blocked destination port is rejected.

---

## Test 5

Close handling.

If destination closes socket, both nodes clean up relay session.

No dead session remains.

---

# Future Stages

Not part of MVP:

* encryption layer;
* multi-hop relay;
* TUN/TAP VPN;
* Android relay;
* reputation-based relay limits;
* payment/accounting;
* relay marketplace.

But MVP should be written in a way that these can be added later.


# Codex Addendum: Relay Program User Workflow

## Implemented Milestone: Consent Corridor (2026-06-24)

The first implementation deliberately stops before `RELAY_OPEN` and
`RELAY_DATA`. It introduces a visible, bidirectional consent corridor:

* `RELAY_REQUEST`, `RELAY_APPROVE`, `RELAY_REJECT`, `RELAY_CANCEL`, and
  `RELAY_CLOSE` are routed as `RELAY` packets;
* every peer has a named state and session identifier visible in the console
  and in Programs → Relay / Tunnel;
* the owner, not a background service, chooses Approve, Reject, Cancel, or
  Close;
* accepting a corridor is protocol-neutral: it is future permission for the
  node's transport services, not an implicit permission for one hidden proxy.

No destination TCP socket, SOCKS listener, TUN/TAP device, or exit forwarding
is created by this milestone. `exit_enabled` remains false by default and is
reserved for the later raw-TCP implementation.

Console commands:

```text
relay start
relay stop
relay request <node_id>
relay approve <node_id>
relay reject <node_id>
relay cancel <node_id>
relay close <node_id>
relay list
```

The next implementation stage is raw TCP only: attach `RELAY_OPEN` and
`RELAY_DATA` to a corridor already in `TUNNEL_ACTIVE`; SOCKS5 follows only
after that path is verified.

Interface semantics:

* **Start Relay** enables this node to receive and visibly decide on corridor
  requests. It does not make the node an Internet exit.
* **Ask** sends a request for transport access to the selected node.
* **Permit** accepts a selected incoming request; **Reject** refuses it;
  **Cancel** withdraws an outgoing request.
* **Close active** ends an already permitted corridor. It is deliberately not
  offered as a substitute for rejecting a request.

Incoming requests are kept as a queue, with the requester node ID and known
transport address shown for each item, so a bootstrap node can handle several
requests one by one.

## Directional session model

Relay state is keyed by the mandatory `relay_id`, not merely by peer node ID.
For one peer, the GUI and console keep two independent directions:

* **Use this node** — this node is the client and asks the peer to relay.
* **Allow this node** — the peer is the client and asks this node to relay.

Both directions may be active concurrently. Closing one does not change the
other. Console close syntax is explicit:

```text
relay close use <node_id>
relay close allow <node_id>
```

Every `RELAY` packet now carries reserved relay-envelope fields:
`relay_id`, `client_node_id`, `exit_node_id`, `hop_count`, and normal packet
`ttl`. The serializer sends them over the wire. `RELAY_DATA` is explicitly
not forwarded through intermediate nodes in this milestone; multi-hop needs a
separate protocol and consent model, so data cannot leak from one session into
another by accidental routing.

## Raw TCP transport MVP

Transport is attached only to an active **Use this node** approval. The client
can request a stream with:

```text
relay tcp <exit_node_id> <host> <port>
```

The console prints the generated session ID after `RELAY_OPEN`; test bytes may
then be sent with:

```text
relay data <session_id> <bytes>
```

The exit validates `relay_id`, client and exit IDs, `session_id`, TTL=1,
direction, active approval, destination, blocked mail ports (25/465/587), and
the session limit before opening a destination TCP socket. `RELAY_DATA` is
fixed at one hop and carries at most the socket reader's 4096-byte chunks.

## Persistent owner permissions

When the exit owner presses Permit, the approved client node ID is stored in
`relay_permissions.dat`. Active corridors and TCP/SOCKS sessions are still
ephemeral and close on shutdown, but a new Ask from an already permitted node
is accepted automatically after restart. The owner can revoke that durable
permission from the console with `relay revoke <node_id>`; GUI revocation is
the next matching control.

---

## GUI Concept

Relay is a Program inside `Programs`.

When user opens Relay Program, GUI shows a list of known nodes that may participate in tunnel/relay relations.

Sources of nodes:

* hard peers;
* soft peers;
* runtime routes;
* bootstrap-known nodes;
* previously approved relay nodes;
* nearby LAN/BLE discovered nodes.

---

# Node List Columns

Each row should show:

```text
Node ID
Name / Alias
Online status
Transport status
Relay status
Trust level
Reputation
Last seen
Actions
```

Reputation may be a placeholder for now.

Example:

```text
94c978be... | bootstrap-1 | online | ready | approved | trusted | reputation: stub | request tunnel
```

---

# Relay Statuses

Use explicit state machine:

```text
OFFLINE
ONLINE
READY
REQUEST_SENT
REQUEST_RECEIVED
TUNNEL_APPROVED
TUNNEL_ACTIVE
TUNNEL_REJECTED
TUNNEL_CANCELLED_BY_US
TUNNEL_CANCELLED_BY_PEER
TUNNEL_CLOSED
ERROR
```

User-facing labels may be localized later.

---

# User Actions

For each node, depending on state:

```text
Request Tunnel
Approve Tunnel
Reject Tunnel
Cancel Request
Close Tunnel
View Details
```

---

# Modal Windows

## Outgoing Request

When user clicks `Request Tunnel`:

```text
Request tunnel through node?

Node:
Transport:
Reputation:
Limits:
Risks:

[Send Request] [Cancel]
```

## Incoming Request

When another node asks for tunnel/relay permission:

```text
Incoming relay/tunnel request

Node:
Known since:
Transport:
Reputation:
Requested mode:
Destination policy:
Bandwidth limit:

[Allow] [Reject]
```

## Tunnel Approved

```text
Tunnel approved

Node:
Mode:
Session ID:
Local endpoint:

[Open details] [Close]
```

## Tunnel Cancelled

```text
Tunnel cancelled

Reason:
By:
Time:
```

---

# Transport Data Placeholder

Node details panel should reserve fields:

```text
IP
Port
Route type
Last seen
Latency
Successful packets
Failed packets
ACK ratio
Transport trust
```

Some fields may be empty initially.

---

# Reputation Placeholder

Reserve structure:

```text
Reputation:
    status: unknown / trusted / suspicious / blocked
    score: stub
    source: local / network / manual
    notes: empty
```

No real reputation calculation required in MVP.

---

# Packet Events for GUI

RelayService should emit events to NodeController / GUI:

```text
relay_node_status_changed
relay_request_received
relay_request_sent
relay_request_approved
relay_request_rejected
relay_tunnel_active
relay_tunnel_closed
relay_error
```

---

# MVP Scope

For the first GUI version, it is enough to:

1. show known nodes;
2. show relay status per node;
3. allow sending tunnel request;
4. show incoming request modal;
5. allow approve/reject;
6. update statuses;
7. keep reputation fields as placeholders.

Actual SOCKS5 forwarding may be implemented after this UI/state layer.

---

# Forwarding Manager MVP Addendum

Forwarding Manager is a user-visible layer over Relay/SOCKS.  It does not add
multi-hop routing in this stage.

Unified capability rows are collected from:

1. approved outgoing relay tunnels;
2. approved incoming relay tunnels;
3. active local SOCKS exit selection;
4. relay-ready peers;
5. RouteManager online/known routes.

Each row reserves:

```text
peer_node_id
online
route_available
tunnel_out_approved
tunnel_in_approved
exit_enabled_by_peer
local_exit_enabled
socks_available
socks_port
active_sessions
bytes_in
bytes_out
latency_ms placeholder
reputation placeholder
```

MVP rules:

```text
SOCKS is local only: 127.0.0.1:1080
Only one selected exit node is active at a time.
Auto-selection chooses an approved, online, route-available exit first.
No UDP.
No mail ports.
No RELAY_DATA auto-routing between sessions.
No multi-hop.
```
