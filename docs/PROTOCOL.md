# Hysteria 2 over HTTP/3 and QUIC

This reference describes the direct QUIC transport in `app/v2.14.1` (`9e099131c474a699d2c310bab676d0d717c497f0`).
The [upstream specification](../hysteria/PROTOCOL.md) defines the protocol.
The linked Go sources establish the behavior of this revision.

One QUIC connection carries three distinct types of traffic:

| Purpose | Carrier | First application field |
| --- | --- | --- |
| Authentication | HTTP/3 request and response | HTTP fields in a HEADERS frame |
| TCP relay | One bidirectional QUIC stream per TCP connection | Request type `0x401` |
| UDP relay | One QUIC DATAGRAM per message or fragment | Session ID |

The layouts below start after QUIC decryption and frame processing.
They do not start at the first byte of an outer UDP packet.
QUIC can split a stream header across packets or deliver it together with relay data.
Only DATAGRAM preserves a message boundary.

## Connection and authentication

The [client](../hysteria/core/client/client.go) connects to the configured server address over UDP.
QUIC uses TLS 1.3 with HTTP/3 application protocol `h3`.
The TLS server name and network destination are separate from the HTTP authority `hysteria`.
The [server](../hysteria/core/server/server.go) associates authentication with this QUIC connection, not with an individual relay stream.

### HTTP fields

The client sends an HTTPS POST without a request body.
The table shows decoded HTTP/3 fields, not literal text lines on the wire.
HTTP/3 uses QPACK for header compression.
The [header codec](../hysteria/core/internal/protocol/http.go) uses Go header names, shown here in lowercase wire form.

| Field | Client request | Successful server response |
| --- | --- | --- |
| `:method` | `POST` | Absent |
| `:scheme` | `https` | Absent |
| `:authority` | `hysteria` | Absent |
| `:path` | `/auth` | Absent |
| `:status` | Absent | `233` |
| `hysteria-auth` | Configured credential string | Absent |
| `hysteria-cc-rx` | Decimal unsigned 64-bit rate | Decimal unsigned 64-bit rate or `auto` |
| `hysteria-udp` | Absent | `true` or `false` |
| `hysteria-padding` | Optional padding | Optional padding |

The upstream notation `:host` corresponds to `:authority`, which Go exposes as `r.Host`.
The status contains only `233`, without a reason phrase.
Both peers ignore received padding.
The [padding generator](../hysteria/core/internal/protocol/padding.go) emits 256–2047 random ASCII letters or digits for each authentication message.

The server checks the method, host and path before it calls the authenticator.
Failed authentication and unrelated requests go to the configured HTTP handler, or return `404` without one.
The client accepts only `233` and closes the connection on any other status.
A repeated matching request on an authenticated connection returns the negotiated service information without changing the identity.
The client then uses the same connection for relay traffic.
It creates a UDP session manager only when the response enables UDP.

### Rate selection

Each peer advertises its receive rate in bytes per second, not bits per second.
The value governs transmission in the opposite direction.

| Header value | Effect on the sender of relay data |
| --- | --- |
| Client sends `0` | Server uses its configured congestion controller. |
| Client sends a positive rate | Server caps that rate at its own positive send limit, if any. |
| Server sends `0` | Client uses its own send rate. |
| Server sends a positive rate | Client caps its send rate at the server rate. A local zero stays zero. |
| Server sends `auto` | Client ignores its send rate and uses its configured congestion controller. |

When the server ignores client bandwidth, it uses its configured controller and returns `auto`.
Otherwise, a positive selected rate activates Brutal congestion control.
A zero selected rate activates the configured controller.

## Binary encoding

The [binary codec](../hysteria/core/internal/protocol/proxy.go) uses unsigned integers in network byte order.
`V` denotes a QUIC variable-length integer, not a base-128 integer.
The first two bits select the total width, including the first byte.
The remaining bits encode the value in big-endian order.

| Prefix bits | Bytes | Value bits |
| --- | ---: | ---: |
| `00` | 1 | 6 |
| `01` | 2 | 14 |
| `10` | 4 | 30 |
| `11` | 8 | 62 |

The writer uses the shortest encoding.
Lengths count bytes and exclude their own encoding.
Addresses contain `host:port` text, including brackets around IPv6 literals, as in `[::1]:443`.
Strings have no terminating zero or separate address-family field.
The bounds below describe receiver checks, not guarantees from the writers.

## TCP relay

The client opens a new stream after authentication.
The server dispatcher peeks at the type and consumes it once before calling `ReadTCPRequest`.
The next integer is the address length, **not** an HTTP/3 frame length.

### Request: client to server

| Order | Encoding | Field |
| ---: | --- | --- |
| 1 | `V` | Type `0x401`, normally `44 01` in hex |
| 2 | `V` | Address length, 1–2048 |
| 3 | Bytes | Destination address |
| 4 | `V` | Padding length, 0–4096 |
| 5 | Bytes | Padding to discard |

### Response: server to client

| Order | Encoding | Field |
| ---: | --- | --- |
| 1 | 1 byte | `00` for success, `01` for failure |
| 2 | `V` | Message length, 0–2048 |
| 3 | Bytes | Diagnostic message |
| 4 | `V` | Padding length, 0–4096 |
| 5 | Bytes | Padding to discard |

The writer generates 64–511 padding bytes per request and 128–1023 per response.
An empty message or padding still requires a zero length field.
The reader consumes each field completely and rejects truncated headers.
The server closes the stream on a malformed request.

Normally, the server connects to the destination before it reports success with `Connected`.
On failure, it sends the error text and closes the stream.
The client treats any nonzero status as failure.
After the headers, each direction carries raw TCP data without further Hysteria lengths or HTTP/3 DATA frames.

Two options affect timing, not the layout:

- Client `FastOpen` permits writes before the reply. The first read consumes the response before returning relay data.
- A server request hook can send `RequestHook enabled` before connecting. A later failure closes the stream without a second response.

## UDP relay

The [client UDP manager](../hysteria/core/client/udp.go) and [server UDP manager](../hysteria/core/server/udp.go) use the same layout in both directions.
The payload starts directly with the session ID, without a stream ID, HTTP context ID or TCP request type.
Offsets start at zero within the QUIC DATAGRAM payload.

| Offset | Encoding | Field |
| --- | --- | --- |
| 0–3 | 4 bytes | Session ID within this QUIC connection |
| 4–5 | 2 bytes | Packet ID for reassembly |
| 6 | 1 byte | Fragment index, starting at zero |
| 7 | 1 byte | Fragment count, normally 1–255 |
| 8 | `V` | Address length, 1–2048 |
| After length | Bytes | Destination on request, source on reply |
| After address | Remaining bytes | At least one payload byte |

The receiver discards malformed messages and continues with the next datagram.
No separate length or padding follows the payload.
The client allocates session IDs sequentially from 1 and drops replies for unknown sessions.
The server creates state for a new ID and removes idle sessions after the configured timeout during periodic cleanup.
Reuse after expiry creates a new session.
There is no close message.

### Size limits and fragmentation

The [pinned QUIC fork](../hysteria/core/go.mod) has transport options beyond the standard QUIC API.
Both endpoints enable datagrams and set `MaxDatagramFrameSize` to 1200.
The client sets `OmitMaxDatagramFrameSize` to `true`.
The server sets `AssumePeerMaxDatagramFrameSize` to 1200.
This pairing is implementation-specific, not a general rule for RFC 9221 peers.
The frame size is **not** the available UDP application payload.

1. Each sender first serializes the whole message with packet ID 0, index 0 and count 1.
2. If the complete message exceeds the 4096-byte send buffer, the sender silently drops it before QUIC sees it.
3. Only `DatagramTooLargeError` triggers fragmentation. The sender chooses a random packet ID from 1 through 65535.
4. The [fragmenter](../hysteria/core/internal/frag/frag.go) subtracts the full Hysteria header size from `MaxDatagramPayloadSize` in the error.
5. Each fragment repeats the session ID, packet ID, count and address. Only the index and data slice change.
6. The sender emits no fragments if the header leaves no payload space or the packet needs more than 255 fragments.

### Reassembly

Each session tracks one fragmented packet at a time.
For counts above one, the receiver rejects indices greater than or equal to the count.
A different packet ID or count replaces the pending set.
The receiver ignores duplicate indices and concatenates the data in index order only after all fragments arrive.
The fragment that completes the set supplies the returned address.
The receiver does not compare addresses across fragments.
QUIC does not retransmit lost DATAGRAM frames.

Send count 1 for an unfragmented message.
This revision also passes count 0 through as a complete message.
Neither case clears a pending fragmented packet.

## Byte examples

These examples use the [codec tests](../hysteria/core/internal/protocol/proxy_test.go), not captured packets.
Spaces separate hexadecimal bytes.
The TCP examples use zero padding, which the readers accept but the writers do not normally generate.

```text
TCP request: type, length, google.com:443, padding length
44 01  0e  67 6f 6f 67 6c 65 2e 63 6f 6d 3a 34 34 33  00

TCP response: success, length, hello world, padding length
00  0b  68 65 6c 6c 6f 20 77 6f 72 6c 64  00

UDP message: session 1, packet 1, index 0, count 1, address length
00 00 00 01  00 01  00  01  0e
65 78 61 6d 70 6c 65 2e 63 6f 6d 3a 38 30
47 45 54 20 2f 6e 6f 74 68 69 6e 67 20 48 54 54 50 2f 31 2e 31 0d 0a
```

The UDP example carries `example.com:80` and `GET /nothing HTTP/1.1\r\n` as opaque data.
Its nonzero packet ID has no effect because the fragment count is one.
The [fragment tests](../hysteria/core/internal/frag/frag_test.go) also cover the 255-fragment boundary.

## Transport references

- [RFC 9000](https://www.rfc-editor.org/rfc/rfc9000): QUIC streams, packets and variable-length integers.
- [RFC 9001](https://www.rfc-editor.org/rfc/rfc9001): TLS protection for QUIC.
- [RFC 9114](https://www.rfc-editor.org/rfc/rfc9114): HTTP/3 request and response framing.
- [RFC 9204](https://www.rfc-editor.org/rfc/rfc9204): QPACK field compression.
- [RFC 9221](https://www.rfc-editor.org/rfc/rfc9221): unreliable QUIC datagrams.
