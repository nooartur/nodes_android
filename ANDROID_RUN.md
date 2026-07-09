# Android build and test

## Build output

Debug APK files are written to:

```text
bin\Debug\net10.0-android\
```

Install the `*-Signed.apk` file on a phone. The APK contains the native
HevSocks5Tunnel bridge for arm64 phones and x86_64 emulators.

## Phone VPN test

1. Start both 2p2 nodes and open `Programs -> Relay / Tunnel`.
2. On the exit node, start Relay and allow the Android node.
3. On Android, start Relay, select the exit node and request a corridor.
4. Wait for `TunnelActive`.
5. Press `Start Phone VPN` and accept the Android system VPN dialog.
6. Check that `VPN on` is visible in the title bar on every page.
7. Open a browser and compare the public address with and without Phone VPN.
8. Press `Stop Phone VPN`; the badge and Android VPN notification must disappear.

The current transparent tunnel routes IPv4, IPv6, TCP and mapped DNS through
the approved 2p2 relay. UDP remains blocked so it cannot leak outside the
tunnel. If the relay corridor is lost, the badge changes to `VPN blocked` and
direct traffic remains blocked until Phone VPN is stopped.

## Native dependency

The TUN-to-SOCKS bridge is the MIT-licensed HevSocks5Tunnel library bundled
from the reproducible F-Droid SocksTun 7.0 package. Details and checksums are
stored in `Native\hev-socks5-tunnel\NOTICE.md`.
