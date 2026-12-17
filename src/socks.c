#include "client.h"
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t host_size(uint8_t type, uint8_t len) {
  switch (type) {
  case 1:
    return 4;
  case 4:
    return 16;
  case 3:
    return len ? (size_t)len + 1 : 0;
  default:
    return 0;
  }
}

static int address(char *out, uint8_t type, const uint8_t *p, size_t n) {
  char host[256];
  if (type == 3) {
    for (size_t i = 1; i < n; i++)
      if (p[i] <= 32 || p[i] == ':' || p[i] == '[' || p[i] == ']')
        return -1;
    memcpy(host, p + 1, n - 1);
    host[n - 1] = 0;
  } else if (!inet_ntop(type == 1 ? AF_INET : AF_INET6, p, host, sizeof host))
    return -1;
  unsigned port = (unsigned)p[n] * 256 + p[n + 1];
  return snprintf(out, ADDRESS + 1, type == 4 ? "[%s]:%u" : "%s:%u", host,
                  port);
}

int reply(struct session *s, uint8_t status) {
  uint8_t b[10] = {5, status, 0, 1, 127, 0, 0, 1};
  if (!status && s->udp >= 0) {
    struct sockaddr_in local;
    socklen_t len = sizeof local;
    if (getsockname(s->udp, (void *)&local, &len))
      return -1;
    memcpy(b + 8, &local.sin_port, 2);
  }
  return send(s->control, b, sizeof b, 0) == sizeof b ? 0 : -1;
}

int negotiate(struct session *s) {
  int fd = s->control;
  uint8_t b[260];
  if (recv(fd, b, 2, MSG_WAITALL) != 2 || b[0] != 5 || !b[1])
    return -1;
  size_t count = b[1];
  if (recv(fd, b, count, MSG_WAITALL) != (ssize_t)count)
    return -1;
  uint8_t method[] = {5, memchr(b, 0, count) ? 0 : 255};
  if (send(fd, method, 2, 0) != 2 || method[1])
    return -1;
  if (recv(fd, b, 5, MSG_WAITALL) != 5 || b[0] != 5 || b[2])
    return -1;
  uint8_t cmd = b[1], type = b[3];
  b[0] = b[4];
  size_t n = host_size(type, b[0]);
  if (!n) {
    reply(s, 8);
    return -1;
  }
  if (recv(fd, b + 1, n + 1, MSG_WAITALL) != (ssize_t)n + 1)
    return -1;
  if (cmd == 1)
    return address(s->target, type, b, n) < 0 ? -1 : 0;
  if (cmd != 3) {
    reply(s, 7);
    return -1;
  }
  struct sockaddr_in local = {.sin_family = AF_INET,
                              .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
  s->peer = local;
  memcpy(&s->peer.sin_port, b + n, 2);
  s->udp = socket(AF_INET, SOCK_DGRAM, 0);
  if (s->udp < 0 || bind(s->udp, (void *)&local, sizeof local)) {
    reply(s, 1);
    return -1;
  }
  return 0;
}

size_t udp_read(struct session *s, uint8_t *data) {
  uint8_t b[MESSAGE + 262];
  struct sockaddr_in from = {0};
  socklen_t len = sizeof from;
  ssize_t r = recvfrom(s->udp, b, sizeof b, MSG_TRUNC, (void *)&from, &len);
  if (r < 5 || (size_t)r > sizeof b || b[0] || b[1] || b[2] ||
      from.sin_addr.s_addr != s->peer.sin_addr.s_addr ||
      (s->peer.sin_port && s->peer.sin_port != from.sin_port))
    return 0;
  size_t n = host_size(b[3], b[4]);
  if (!n || (size_t)r <= n + 6 || address(s->target, b[3], b + 4, n) < 0)
    return 0;
  size_t size = (size_t)r - n - 6;
  if (size > MESSAGE)
    return 0;
  s->peer = from;
  memcpy(data, b + n + 6, size);
  return size;
}

void udp_reply(struct session *s, const char *addr, const uint8_t *data,
               size_t n) {
  const char *colon = strrchr(addr, ':');
  if (!colon || colon == addr || !colon[1] || !s->peer.sin_port)
    return;
  char *end;
  long port = strtol(colon + 1, &end, 10);
  if (*end || port < 1 || port > 65535)
    return;
  size_t len = (size_t)(colon - addr);
  if (*addr == '[' && len > 2 && colon[-1] == ']') {
    addr++;
    len -= 2;
  }
  if (!len || len > 255)
    return;
  char host[256];
  memcpy(host, addr, len);
  host[len] = 0;
  uint8_t b[MESSAGE + 262] = {0};
  size_t i;
  if (inet_pton(AF_INET, host, b + 4) == 1) {
    b[3] = 1;
    i = 8;
  } else if (inet_pton(AF_INET6, host, b + 4) == 1) {
    b[3] = 4;
    i = 20;
  } else {
    b[3] = 3;
    b[4] = (uint8_t)len;
    memcpy(b + 5, host, len);
    i = 5 + len;
  }
  b[i++] = (uint8_t)(port >> 8);
  b[i++] = (uint8_t)port;
  if (n > sizeof b - i)
    return;
  memcpy(b + i, data, n);
  sendto(s->udp, b, i + n, 0, (void *)&s->peer, sizeof s->peer);
}
