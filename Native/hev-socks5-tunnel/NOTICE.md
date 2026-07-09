# HevSocks5Tunnel

The bundled Android native libraries provide the TUN-to-SOCKS packet bridge.

- Project: https://github.com/heiher/hev-socks5-tunnel
- License: MIT (see `LICENSE`)
- Binary source: reproducible F-Droid SocksTun 7.0 package (`hev.sockstun_11.apk`)
- APK SHA-256: `CE24FF0A284E44031277F16FB81D6E08036B871565033AEEB3148442F6BA490C`
- Architectures: arm64-v8a, armeabi-v7a, x86, x86_64

The native API is called directly from .NET using the upstream exported C ABI.
The upstream Android binary also registers JNI methods for
`hev.sockstun.TProxyService`; a minimal declaration-only compatibility class is
included in this project so `JNI_OnLoad` succeeds without bundling the SocksTun
application itself.
