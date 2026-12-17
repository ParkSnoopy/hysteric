# Hysteric client

Hysteric provides a local SOCKS5 proxy and an [OpenWrt gateway](#openwrt-gateway) for Hysteria 2 on Linux.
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

## Check the C client

Initialize the C submodules above and install CMake, Ninja, Clang, clang-format and clang-tidy (tested with LLVM 19).
From the repository root, run `cmake -P cmake/lint.cmake`.
This checks formatting and runs static analysis with native compile commands in `build/lint/`.
Warnings in project code fail the check. The OpenWrt build does not require these lint tools.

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

## OpenWrt gateway

The gateway shares one authenticated QUIC connection across 64 TCP streams and 256 UDP mappings.
It handles IPv4 TCP and UDP on one trusted LAN device.
The gateway needs a LAN firewall zone that accepts input from those clients.
Do not select a WAN or an untrusted guest network.

The packages target OpenWrt 25.12.6 on `armsr/armv7` with APK v3.
The example uses the `arm_cortex-a15_neon-vfpv4` package architecture.
On the router, check `ubus call system board`, `grep DISTRIB_ARCH /etc/openwrt_release` and `df -h /overlay`.
The generic CPU name from `apk --print-arch` does not identify the OpenWrt package feed.
Disable software and hardware flow offloading in the firewall settings.

On x86-64 Linux, use CMake 3.21 or later, Git, Ninja, Zig, GNU Make, binutils and tar with zstd support.
Run these commands from the repository root:

```sh
cmake -P cmake/apk.cmake
sha256sum build/apk/*.apk
```

The script initializes missing C submodules and builds the ARMv7 client and both packages.
It downloads the [OpenWrt ImageBuilder](https://downloads.openwrt.org/releases/25.12.6/targets/armsr/armv7/) and checks its SHA-256 hash before extraction.
To use a local ImageBuilder for a compatible ARMv7-A target, set the `IMAGEBUILDER` environment variable to its absolute directory.
The build reads the package architecture from the ImageBuilder. It does not change the CPU instructions.

Copy both packages from `build/apk/` to `/tmp/` on the router.
Check their SHA-256 hashes on the router before installation.
The build does not sign local packages. Use `--allow-untrusted` only for the two files you built and checked.
Install dependencies from signed OpenWrt feeds first. Run these commands on the router:

```sh
apk update
apk add firewall4 kmod-nft-tproxy kmod-nft-fib ip-full ca-bundle luci-base rpcd-mod-file
apk add --no-network --allow-untrusted /tmp/hysteric-1-r1.apk /tmp/luci-app-hysteric-1-r1.apk
```

On a disposable initramfs system, APK can reject local packages because the filesystem is temporary.
Only for that test, add `--force-non-repository` to the last command. A reboot discards the installation.
To remove the packages, run `apk del luci-app-hysteric hysteric`. APK can retain a modified `/etc/config/hysteric`.

1. Open **Services / Hysteric** in LuCI over a trusted HTTPS connection.
2. Enter the server, UDP port, username and password.
3. Set the TLS server name if it differs from the server address.
4. For a private certificate, check its fingerprint independently before you paste the public PEM certificate.
5. Check **Routing** and **DNS**.
6. Select **Save & Apply**. This does not connect the gateway.
7. Select **Connect**. Check DNS and HTTPS from a LAN device without an application proxy.
8. Enable **Connect on boot** only after a successful test.

The router stores credentials in `/etc/config/hysteric` with mode `0600`, not encrypted.
Restrict LuCI access and protect configuration backups.
The running service uses a private snapshot until you disconnect and reconnect.
Use `/etc/init.d/hysteric state` for status or `/etc/init.d/hysteric stop` to restore direct access.

### Routing policy

- MAC and destination network exclusions bypass interception, including DNS.
- Other IPv4 requests to port 53 use the configured resolver through the tunnel, even for the router address.
  Local DNS names from the router are unavailable to those clients.
- Router traffic, including server name resolution, stays outside the tunnel.
- Local addresses, private networks, shared address space, link-local addresses and multicast bypass the proxy except for DNS.
- The gateway blocks external IPv6 and other external protocols instead of forwarding them directly.
- Traffic stays blocked during authentication and service recovery. Explicit disconnect removes the policy.
  This protection requires the installed rules. It does not cover boot before activation or manual firewall removal.
- Reserve local port `15990`, mark bit `0x40000`, rule priority `10903` and table `10903` for Hysteric.
- The counters show application bytes, not QUIC overhead. They reset on a new tunnel.

## Run SOCKS5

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
