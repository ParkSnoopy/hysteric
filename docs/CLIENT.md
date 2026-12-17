# Hysteric client

Hysteric provides a local SOCKS5 proxy for Hysteria 2 on Linux.
It supports TCP CONNECT and UDP ASSOCIATE over [direct QUIC](PROTOCOL.md).
The listener accepts connections only on `127.0.0.1`.
Any local user can use the proxy while it runs.

## Build a static executable

Use CMake 3.21 or later, Ninja and `musl-gcc` with C23 support.
Run these commands from the repository root:

```sh
git submodule update --init vendor/ngtcp2 vendor/nghttp3 vendor/wolfssl
git -C vendor/nghttp3 submodule update --init lib/sfparse
cmake -S . -B build/musl -G Ninja --toolchain cmake/musl.cmake
cmake --build build/musl
```

The build uses the pinned C sources for [ngtcp2](../vendor/ngtcp2/COPYING),
[nghttp3](../vendor/nghttp3/COPYING), [sfparse](../vendor/nghttp3/lib/sfparse/COPYING)
and [wolfSSL](../vendor/wolfssl/LICENSING).
It does not require Go or the Hysteria reference submodule.
For AddressSanitizer and UndefinedBehaviorSanitizer, use a separate native Debug build without the static toolchain.

## OpenWrt on ARMv7

For a 32-bit ARMv7-A Linux system, use Zig as the C cross-compiler instead of `musl-gcc`.
Initialize the same submodules as above.

```sh
cmake -S . -B build/openwrt-armv7 -G Ninja --toolchain cmake/openwrt-armv7.cmake
cmake --build build/openwrt-armv7
```

`build/openwrt-armv7/hysteric` is a static, little-endian ARM executable for the Cortex-A9 with the soft-float ABI.
It is not a firmware image or an OpenWrt package.
On a compatible OpenWrt system, copy it to `/tmp/hysteric` for a temporary test.
Run `chmod 755 /tmp/hysteric` on the router.
Use `/tmp/hysteric` instead of `./build/musl/hysteric` below.
Supply the credential and any private CA file separately.
The proxy listens on the router's loopback interface, not the LAN.

## Run

```text
hysteric HOST PORT SOCKS_PORT [TLS_NAME [CA_FILE]]
```

Set `HYSTERIC_AUTH` to the server credential.
For example, use Bash to enter the credential without including it in shell history:

```bash
read -rs -p 'Hysteria credential: ' HYSTERIC_AUTH
HYSTERIC_AUTH="$HYSTERIC_AUTH" ./build/musl/hysteric vpn.example.org 443 1080
```

Replace `vpn.example.org` and `443` with your server address and UDP port.
The client checks the certificate against `TLS_NAME`, which defaults to `HOST`.
For an IP address, supply the DNS name on the certificate as `TLS_NAME`.
The default CA bundle is `/etc/ssl/certs/ca-certificates.crt`.
For a private CA, supply its PEM file after `TLS_NAME`.

Configure applications to use SOCKS5 at `127.0.0.1:1080`.
To resolve destination names on the server, use `socks5h` in curl:

```sh
curl -fsSL --proxy socks5h://127.0.0.1:1080 https://example.org/
```

## Limits

- Each SOCKS5 connection gets a separate worker and authenticated QUIC connection. The listener allows 64 concurrent workers.
- The client uses QUIC congestion control, not fixed-rate Brutal.
- After local TCP EOF, the client waits for acknowledgement of all outgoing bytes. It then allows two idle seconds for replies.
- Keep the TCP control connection open during UDP ASSOCIATE. Use one local UDP source port per association.
- The client accepts UDP payloads up to 4096 bytes. The server's 4096-byte reply buffer must also fit the Hysteria header.
- The client handles Hysteria fragmentation but rejects SOCKS5 fragments with nonzero `FRAG`.
