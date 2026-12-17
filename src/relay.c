#include "client.h"
#include <errno.h>
#include <netdb.h>
#include <nghttp3/nghttp3.h>
#include <ngtcp2/ngtcp2_crypto.h>
#include <ngtcp2/ngtcp2_crypto_wolfssl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>
#include <wolfssl/options.h>
#include <wolfssl/ssl.h>

enum { WINDOW = 131072, FRAME = 1100 };
enum phase { HANDSHAKE, AUTH, ACCEPTED, CONNECTING, RELAY, DONE, FAILED };
struct connection {
  struct session *s;
  int fd;
  ngtcp2_conn *q;
  nghttp3_conn *h;
  ngtcp2_crypto_conn_ref ref;
  WOLFSSL *tls;
  ngtcp2_path path;
  struct sockaddr_storage local, remote;
  enum phase phase;
  bool ok, udp, eof, ready;
  uint64_t drain_until;
  int64_t stream, auth;
  // ngtcp2 borrows sent bytes until it acknowledges their offsets.
  uint8_t tx[WINDOW];
  uint64_t acked, sent, end;
  uint8_t response[6200];
  size_t used;
  uint8_t packet[MESSAGE], frame[FRAME];
  size_t pending, cursor, header;
  uint16_t sequence;
  struct {
    uint16_t id, offset[255], length[255];
    uint8_t count, received, data[MESSAGE];
    size_t size;
    char addr[ADDRESS + 1];
  } parts;
};

static uint64_t now(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint64_t)t.tv_sec * NGTCP2_SECONDS + (uint64_t)t.tv_nsec;
}

static void random_bytes(uint8_t *p, size_t n, const ngtcp2_rand_ctx *) {
  if (getrandom(p, n, 0) != (ssize_t)n)
    abort();
}
static int new_id(ngtcp2_conn *, ngtcp2_cid *id,
                  ngtcp2_stateless_reset_token *token, size_t n, void *) {
  random_bytes(id->data, n, NULL);
  id->datalen = n;
  random_bytes(token->data, sizeof token->data, NULL);
  return 0;
}
static ngtcp2_conn *get_conn(ngtcp2_crypto_conn_ref *ref) {
  return ref->user_data;
}

// Outbound address lengths never exceed 2048. Accept all four widths on input.
static size_t put_address(uint8_t *p, const char *addr) {
  size_t n = strlen(addr), i = 0;
  if (n >= 64)
    p[i++] = (uint8_t)(0x40 | (n >> 8));
  p[i++] = (uint8_t)n;
  memcpy(p + i, addr, n);
  return i + n;
}
static int field(const uint8_t *p, size_t n, size_t *i, size_t max,
                 size_t *len) {
  if (*i >= n)
    return 0;
  size_t width = (size_t)1 << (p[*i] >> 6);
  if (width > n - *i)
    return 0;
  uint64_t v = p[(*i)++] & 63u;
  for (size_t j = 1; j < width; j++)
    v = (v << 8) | p[(*i)++];
  if (v > max)
    return -1;
  *len = (size_t)v;
  return v <= n - *i;
}

static void udp_prepare(struct connection *c) {
  size_t n = udp_read(c->s, c->packet);
  if (!n)
    return;
  uint8_t *p = c->frame;
  c->header = 8 + put_address(p + 8, c->s->target);
  if (c->header >= FRAME)
    return;
  size_t chunk = FRAME - c->header;
  p[3] = 1;
  p[6] = 0;
  p[7] = (uint8_t)((n + chunk - 1) / chunk);
  if (!++c->sequence)
    ++c->sequence;
  p[4] = p[7] > 1 ? (uint8_t)(c->sequence >> 8) : 0;
  p[5] = p[7] > 1 ? (uint8_t)c->sequence : 0;
  c->pending = n;
  c->cursor = 0;
}

static int datagram(ngtcp2_conn *, uint32_t, const uint8_t *p, size_t n,
                    void *arg) {
  struct connection *c = arg;
  if (!c->ready || c->s->udp < 0 || n < 9 || memcmp(p, "\0\0\0\1", 4))
    return 0;
  size_t i = 8, len;
  if (field(p, n, &i, ADDRESS, &len) != 1 || !len || n - i <= len ||
      memchr(p + i, 0, len))
    return 0;
  char addr[ADDRESS + 1];
  memcpy(addr, p + i, len);
  addr[len] = 0;
  i += len;
  n -= i;
  uint8_t index = p[6], count = p[7];
  if (!count || index >= count || n > MESSAGE)
    return 0;
  if (count == 1) {
    udp_reply(c->s, addr, p + i, n);
    return 0;
  }
  uint16_t id = (uint16_t)(p[4] * 256 + p[5]);
  if (c->parts.id != id || c->parts.count != count) {
    memset(&c->parts, 0, sizeof c->parts);
    c->parts.id = id;
    c->parts.count = count;
    memcpy(c->parts.addr, addr, len + 1);
  }
  if (strcmp(addr, c->parts.addr) || c->parts.length[index] ||
      n > MESSAGE - c->parts.size)
    return 0;
  c->parts.offset[index] = (uint16_t)c->parts.size;
  c->parts.length[index] = (uint16_t)n;
  memcpy(c->parts.data + c->parts.size, p + i, n);
  c->parts.size += n;
  if (++c->parts.received == count) {
    uint8_t buf[MESSAGE];
    size_t off = 0;
    for (unsigned j = 0; j < count; j++) {
      memcpy(buf + off, c->parts.data + c->parts.offset[j], c->parts.length[j]);
      off += c->parts.length[j];
    }
    udp_reply(c->s, addr, buf, off);
  }
  return 0;
}

static int ready(struct connection *c) {
  if (reply(c->s, 0))
    return -1;
  c->ready = true;
  c->phase = RELAY;
  alarm(0);
  return 0;
}

static int output(int fd, const uint8_t *p, size_t n) {
  while (n) {
    ssize_t w = send(fd, p, n, 0);
    if (w <= 0)
      return -1;
    p += w;
    n -= (size_t)w;
  }
  return 0;
}
static int tcp_receive(struct connection *c, const uint8_t *p, size_t n) {
  if (c->phase == CONNECTING) {
    size_t take = sizeof c->response - c->used;
    if (take > n)
      take = n;
    if (take)
      memcpy(c->response + c->used, p, take);
    c->used += take;
    size_t i = 1, len;
    for (unsigned k = 0; k < 2; k++) {
      int rc = field(c->response, c->used, &i, k ? 4096 : 2048, &len);
      if (rc <= 0)
        return rc;
      i += len;
    }
    if (c->response[0] || ready(c))
      return -1;
    if (output(c->s->control, c->response + i, c->used - i))
      return -1;
    p += take;
    n -= take;
  }
  return output(c->s->control, p, n);
}
static int stream_data(ngtcp2_conn *q, uint32_t flags, int64_t id, uint64_t,
                       const uint8_t *p, size_t n, void *arg, void *) {
  struct connection *c = arg;
  int fin = (flags & NGTCP2_STREAM_DATA_FLAG_FIN) != 0;
  if (id == c->stream) {
    c->drain_until = 0;
    if (tcp_receive(c, p, n))
      return NGTCP2_ERR_CALLBACK_FAILURE;
    if (fin)
      c->phase = c->ready ? DONE : FAILED;
  } else if (nghttp3_conn_read_stream2(c->h, id, p, n, fin, now()) < 0)
    return NGTCP2_ERR_CALLBACK_FAILURE;
  ngtcp2_conn_extend_max_stream_offset(q, id, n);
  ngtcp2_conn_extend_max_offset(q, n);
  return 0;
}
static int ack(ngtcp2_conn *, int64_t id, uint64_t off, uint64_t n, void *arg,
               void *) {
  struct connection *c = arg;
  if (id == c->stream)
    c->acked = off + n;
  else if (nghttp3_conn_add_ack_offset(c->h, id, n))
    return NGTCP2_ERR_CALLBACK_FAILURE;
  return 0;
}
static int closed(ngtcp2_conn *, uint32_t, int64_t id, uint64_t code, void *arg,
                  void *) {
  struct connection *c = arg;
  if (id == c->stream)
    c->phase = c->ready && !code ? DONE : FAILED;
  if (id == c->auth && c->phase == AUTH)
    c->phase = FAILED;
  return 0;
}
static bool equal(nghttp3_rcbuf *buf, const char *str) {
  nghttp3_vec v = nghttp3_rcbuf_get_buf(buf);
  return v.len == strlen(str) && !memcmp(v.base, str, v.len);
}
static int header(nghttp3_conn *, int64_t id, int32_t token,
                  nghttp3_rcbuf *name, nghttp3_rcbuf *value, uint8_t, void *arg,
                  void *) {
  struct connection *c = arg;
  if (id == c->auth && c->phase == AUTH) {
    if (token == NGHTTP3_QPACK_TOKEN__STATUS)
      c->ok = equal(value, "233");
    if (equal(name, "hysteria-udp"))
      c->udp = equal(value, "true");
  }
  return 0;
}
static int headers_done(nghttp3_conn *, int64_t id, int, void *arg, void *) {
  struct connection *c = arg;
  if (id == c->auth && c->phase == AUTH) {
    c->phase = c->ok ? ACCEPTED : FAILED;
    if (!c->ok)
      fputs("Hysteria authentication failed\n", stderr);
  }
  return 0;
}

static int authenticate(struct connection *c) {
  int64_t control, enc, dec;
  const unsigned char *proto = NULL;
  unsigned len = 0;
  wolfSSL_get0_alpn_selected(c->tls, &proto, &len);
  if (len != 2 || memcmp(proto, "h3", 2))
    return -1;
  if (ngtcp2_conn_open_uni_stream(c->q, &control, NULL) ||
      ngtcp2_conn_open_uni_stream(c->q, &enc, NULL) ||
      ngtcp2_conn_open_uni_stream(c->q, &dec, NULL) ||
      nghttp3_conn_bind_control_stream(c->h, control) ||
      nghttp3_conn_bind_qpack_streams(c->h, enc, dec) ||
      ngtcp2_conn_open_bidi_stream(c->q, &c->auth, NULL))
    return -1;
#define NV(k, v)                                                               \
  {(uint8_t *)(k), (uint8_t *)(v), sizeof(k) - 1, strlen(v),                   \
   NGHTTP3_NV_FLAG_NONE}
  nghttp3_nv fields[] = {
      NV(":method", "POST"),        NV(":scheme", "https"),
      NV(":authority", "hysteria"), NV(":path", "/auth"),
      NV("hysteria-cc-rx", "0"),    NV("hysteria-auth", c->s->auth)};
#undef NV
  fields[5].flags = NGHTTP3_NV_FLAG_NEVER_INDEX;
  c->phase = AUTH;
  return nghttp3_conn_submit_request(
      c->h, c->auth, fields, sizeof fields / sizeof *fields, NULL, NULL);
}

static int begin(struct connection *c) {
  if (c->s->udp >= 0) {
    if (!c->udp || ngtcp2_conn_get_remote_transport_params2(c->q)
                           ->max_datagram_frame_size < FRAME + 3) {
      fputs("Server did not enable UDP relay\n", stderr);
      return -1;
    }
    return ready(c);
  }
  if (ngtcp2_conn_open_bidi_stream(c->q, &c->stream, NULL))
    return -1;
  c->tx[0] = 0x44;
  c->tx[1] = 1;
  c->end = 2 + put_address(c->tx + 2, c->s->target);
  c->tx[c->end++] = 0;
  c->phase = CONNECTING;
  return 0;
}

static int setup(struct connection *c, WOLFSSL_CTX *ctx) {
  struct session *s = c->s;
  struct addrinfo hints = {.ai_socktype = SOCK_DGRAM,
                           .ai_flags = AI_NUMERICSERV},
                  *list;
  int err = getaddrinfo(s->host, s->port, &hints, &list);
  if (err) {
    fprintf(stderr, "Server address: %s\n", gai_strerror(err));
    return -1;
  }
  for (struct addrinfo *a = list; a; a = a->ai_next) {
    int fd = socket(a->ai_family, SOCK_DGRAM, 0);
    if (fd < 0)
      continue;
    if (!connect(fd, a->ai_addr, a->ai_addrlen)) {
      c->fd = fd;
      memcpy(&c->remote, a->ai_addr, a->ai_addrlen);
      c->path.remote = (ngtcp2_addr){(void *)&c->remote, a->ai_addrlen};
      break;
    }
    close(fd);
  }
  freeaddrinfo(list);
  socklen_t len = sizeof c->local;
  if (c->fd < 0 || getsockname(c->fd, (void *)&c->local, &len))
    return -1;
  c->path.local = (ngtcp2_addr){(void *)&c->local, len};
  ngtcp2_callbacks cb = {
      .client_initial = ngtcp2_crypto_client_initial_cb,
      .recv_crypto_data = ngtcp2_crypto_recv_crypto_data_cb,
      .encrypt = ngtcp2_crypto_encrypt_cb,
      .decrypt = ngtcp2_crypto_decrypt_cb,
      .hp_mask = ngtcp2_crypto_hp_mask_cb,
      .recv_retry = ngtcp2_crypto_recv_retry_cb,
      .rand = random_bytes,
      .update_key = ngtcp2_crypto_update_key_cb,
      .delete_crypto_aead_ctx = ngtcp2_crypto_delete_crypto_aead_ctx_cb,
      .delete_crypto_cipher_ctx = ngtcp2_crypto_delete_crypto_cipher_ctx_cb,
      .version_negotiation = ngtcp2_crypto_version_negotiation_cb,
      .get_new_connection_id2 = new_id,
      .get_path_challenge_data2 = ngtcp2_crypto_get_path_challenge_data2_cb,
      .recv_stream_data = stream_data,
      .acked_stream_data_offset = ack,
      .stream_close = closed,
      .recv_datagram = datagram};
  ngtcp2_settings settings;
  ngtcp2_settings_default(&settings);
  settings.initial_ts = now();
  ngtcp2_transport_params tp;
  ngtcp2_transport_params_default(&tp);
  tp.initial_max_streams_uni = 3;
  tp.initial_max_stream_data_uni = 65536;
  tp.initial_max_stream_data_bidi_local = WINDOW;
  tp.initial_max_data = WINDOW * 2;
  tp.max_datagram_frame_size = 1200;
  tp.max_idle_timeout = 60 * NGTCP2_SECONDS;
  ngtcp2_cid dcid = {.datalen = 16}, scid = {.datalen = 8};
  random_bytes(dcid.data, dcid.datalen, NULL);
  random_bytes(scid.data, scid.datalen, NULL);
  if (ngtcp2_conn_client_new(&c->q, &dcid, &scid, &c->path, NGTCP2_PROTO_VER_V1,
                             &cb, &settings, &tp, NULL, c))
    return -1;
  ngtcp2_conn_set_keep_alive_timeout(c->q, 10 * NGTCP2_SECONDS);
  c->ref = (ngtcp2_crypto_conn_ref){.get_conn = get_conn, .user_data = c->q};
  if (ngtcp2_crypto_wolfssl_configure_client_context(ctx) ||
      wolfSSL_CTX_load_verify_locations(ctx, s->ca, NULL) != WOLFSSL_SUCCESS) {
    fputs("Cannot load TLS trust anchors\n", stderr);
    return -1;
  }
  wolfSSL_CTX_set_verify(ctx, WOLFSSL_VERIFY_PEER, NULL);
  c->tls = wolfSSL_new(ctx);
  size_t hostlen = strlen(s->name);
  if (!c->tls || !hostlen || hostlen > 255 ||
      wolfSSL_set_app_data(c->tls, &c->ref) != WOLFSSL_SUCCESS)
    return -1;
  wolfSSL_set_connect_state(c->tls);
  wolfSSL_set_quic_transport_version(c->tls, 0x39);
  if (wolfSSL_check_domain_name(c->tls, s->name) != WOLFSSL_SUCCESS ||
      wolfSSL_UseSNI(c->tls, WOLFSSL_SNI_HOST_NAME, s->name,
                     (unsigned short)hostlen) != WOLFSSL_SUCCESS ||
      wolfSSL_UseALPN(c->tls, "h3", 2, WOLFSSL_ALPN_FAILED_ON_MISMATCH) !=
          WOLFSSL_SUCCESS)
    return -1;
  ngtcp2_conn_set_tls_native_handle(c->q, c->tls);
  nghttp3_callbacks http = {.recv_header = header, .end_headers = headers_done};
  nghttp3_settings opts;
  nghttp3_settings_default(&opts);
  opts.max_field_section_size = 16384;
  return nghttp3_conn_client_new(&c->h, &http, &opts, NULL, c);
}

static ngtcp2_ssize compose(struct connection *c, uint8_t *buf, size_t cap,
                            uint64_t ts) {
  int64_t id = -1;
  int fin = 0;
  nghttp3_vec vec;
  nghttp3_ssize count = nghttp3_conn_writev_stream(c->h, &id, &fin, &vec, 1);
  if (count < 0)
    return NGTCP2_ERR_CALLBACK_FAILURE;
  ngtcp2_ssize used = -1, n;
  if (id >= 0) {
    n = ngtcp2_conn_write_stream(c->q, NULL, NULL, buf, cap, &used,
                                 fin ? NGTCP2_WRITE_STREAM_FLAG_FIN : 0, id,
                                 count ? vec.base : NULL, count ? vec.len : 0,
                                 ts);
    if (used >= 0 && nghttp3_conn_add_write_offset(c->h, id, (size_t)used))
      return NGTCP2_ERR_CALLBACK_FAILURE;
  } else if (c->pending) {
    size_t size = FRAME - c->header;
    if (size > c->pending)
      size = c->pending;
    memcpy(c->frame + c->header, c->packet + c->cursor, size);
    int accepted = 0;
    n = ngtcp2_conn_write_datagram(c->q, NULL, NULL, buf, cap, &accepted, 0, 0,
                                   c->frame, c->header + size, ts);
    if (accepted) {
      c->cursor += size;
      c->pending -= size;
      c->frame[6]++;
    }
  } else if (c->sent < c->end) {
    size_t pos = c->sent % WINDOW, size = WINDOW - pos;
    if (size > c->end - c->sent)
      size = (size_t)(c->end - c->sent);
    n = ngtcp2_conn_write_stream(c->q, NULL, NULL, buf, cap, &used, 0,
                                 c->stream, c->tx + pos, size, ts);
    if (used >= 0)
      c->sent += (uint64_t)used;
  } else
    return ngtcp2_conn_write_pkt(c->q, NULL, NULL, buf, cap, ts);
  if (n == NGTCP2_ERR_STREAM_DATA_BLOCKED)
    return ngtcp2_conn_write_pkt(c->q, NULL, NULL, buf, cap, ts);
  return n;
}

static int run(struct connection *c) {
  struct session *s = c->s;
  uint8_t buf[65536];
  while (c->phase != DONE && c->phase != FAILED) {
    if (c->phase == HANDSHAKE && ngtcp2_conn_get_handshake_completed2(c->q) &&
        authenticate(c))
      return -1;
    if (c->phase == ACCEPTED && begin(c))
      return -1;
    uint64_t ts = now();
    for (;;) {
      ngtcp2_ssize n = compose(c, buf, 1500, ts);
      if (n < 0) {
        fprintf(stderr, "QUIC write: %s\n", ngtcp2_strerror((int)n));
        return -1;
      }
      if (!n)
        break;
      if (send(c->fd, buf, (size_t)n, 0) != n)
        return -1;
    }
    ngtcp2_conn_update_pkt_tx_time(c->q, ts);
    uint64_t expiry = ngtcp2_conn_get_expiry2(c->q);
    ts = now();
    // Upstream closes both directions on FIN. Drain replies after local EOF.
    if (c->eof && c->acked == c->end) {
      if (!c->drain_until)
        c->drain_until = ts + 2 * NGTCP2_SECONDS;
      if (ts >= c->drain_until)
        return 0;
      if (expiry > c->drain_until)
        expiry = c->drain_until;
    }
    uint64_t ms = expiry <= ts ? 0 : 1 + (expiry - ts) / NGTCP2_MILLISECONDS;
    size_t space = WINDOW - (size_t)(c->end - c->acked);
    struct pollfd fds[] = {
        {c->fd, POLLIN, 0},
        {c->ready && !c->eof && space ? s->control : -1, POLLIN, 0},
        {c->ready && !c->pending ? s->udp : -1, POLLIN, 0}};
    if (poll(fds, 3, ms > 10000 ? 10000 : (int)ms) < 0) {
      if (errno == EINTR)
        continue;
      return -1;
    }
    if (fds[0].revents) {
      ssize_t n = recv(c->fd, buf, sizeof buf, 0);
      if (n < 0) {
        perror("QUIC receive");
        return -1;
      }
      int rc =
          ngtcp2_conn_read_pkt(c->q, &c->path, NULL, buf, (size_t)n, now());
      if (rc) {
        fprintf(stderr, "QUIC read: %s (TLS alert %u)\n", ngtcp2_strerror(rc),
                ngtcp2_conn_get_tls_alert(c->q));
        return -1;
      }
    }
    if (fds[1].revents) {
      if (s->udp >= 0)
        return 0;
      size_t pos = c->end % WINDOW;
      if (space > WINDOW - pos)
        space = WINDOW - pos;
      ssize_t n = recv(s->control, c->tx + pos, space, 0);
      if (n < 0)
        return -1;
      if (!n)
        c->eof = true;
      c->end += (uint64_t)n;
    }
    if (fds[2].revents)
      udp_prepare(c);
    ts = now();
    if (ts >= ngtcp2_conn_get_expiry2(c->q) &&
        ngtcp2_conn_handle_expiry(c->q, ts))
      return -1;
  }
  return c->phase == DONE ? 0 : -1;
}

int relay(struct session *s) {
  struct connection c = {.s = s, .fd = -1, .stream = -1, .auth = -1};
  struct timeval timeout = {.tv_sec = 15};
  if (setsockopt(s->control, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout))
    return 1;
  WOLFSSL_CTX *ctx = wolfSSL_CTX_new(wolfTLSv1_3_client_method());
  int failed = !ctx || setup(&c, ctx) || run(&c);
  if (!c.ready)
    reply(s, 1);
  if (c.q) {
    if (c.ready) {
      ngtcp2_ccerr err;
      ngtcp2_ccerr_default(&err);
      uint8_t packet[1500];
      ngtcp2_ssize n = ngtcp2_conn_write_connection_close(
          c.q, NULL, NULL, packet, sizeof packet, &err, now());
      if (n > 0)
        send(c.fd, packet, (size_t)n, 0);
    }
    ngtcp2_conn_del(c.q);
  }
  if (c.h)
    nghttp3_conn_del(c.h);
  wolfSSL_free(c.tls);
  wolfSSL_CTX_free(ctx);
  wolfSSL_Cleanup();
  return failed;
}
