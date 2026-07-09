# node_android

Android shell for the same 2p2 node core.

Current stage:

- Android Studio / Gradle project is present.
- C++ is connected through CMake + JNI.
- The first native facade uses the shared `identity.h` logic to create/read `identity.dat`.
- The app shows:
  - `ANDROID NODE STARTED`
  - `node_id`
  - `log path`
  - bootstrap/peers file contents
  - a small native event log

Build from Android Studio by opening the repository root and running the `node_android` app configuration.

Next transport step:

1. Move platform-independent packet/serializer/route code into `core/`.
2. Add Android platform wrappers for `log()`, writable storage, and time.
3. Start TCP/UDP transport after the minimal UI is installable.
4. Add small tests for HELLO serialization and bootstrap peer parsing before enabling network connect.
