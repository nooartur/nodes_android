# 2p2 core

This directory is the shared surface for non-UI node logic.

The first Android step keeps behavior in the original files and exposes them
through forwarding headers. That lets `node_android` include the same protocol
types as `node_console` and `node_gui` without making a second copy.

Planned extraction order:

1. `packet.h` and `serializer.h`
2. `identity.h`
3. `routemanager.h/.cpp`
4. transport protocol logic
5. mail, relay, seed models
