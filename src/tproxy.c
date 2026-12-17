#include "client.h"
#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int endpoint(int type, const struct sockaddr_in *addr, bool listener) {
  int fd = socket(AF_INET, type | SOCK_NONBLOCK, 0), yes = 1;
  if (fd < 0)
    return -1;
  if (setsockopt(fd, IPPROTO_IP, IP_TRANSPARENT, &yes, sizeof yes) ||
      ((!listener || type == SOCK_STREAM) &&
       setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes)) ||
      (listener && type == SOCK_DGRAM &&
       setsockopt(fd, IPPROTO_IP, IP_RECVORIGDSTADDR, &yes, sizeof yes)) ||
      bind(fd, (const void *)addr, sizeof *addr) ||
      (type == SOCK_STREAM && listen(fd, FLOWS))) {
    close(fd);
    return -1;
  }
  return fd;
}

int transparent(struct session *s, uint16_t port, const char *dns) {
  struct in_addr resolver;
  if (inet_pton(AF_INET, dns, &resolver) != 1)
    return 2;
  struct gateway gateway = {.dns = dns};
  s->gateway = &gateway;
  struct sockaddr_in local = {.sin_family = AF_INET,
                              .sin_port = htons(port),
                              .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
  s->control = endpoint(SOCK_STREAM, &local, true);
  if (s->control >= 0)
    s->udp = endpoint(SOCK_DGRAM, &local, true);
  if (s->control < 0 || s->udp < 0) {
    perror("TPROXY listen");
    return 1;
  }
  return relay(s);
}

static bool target(struct session *s, struct sockaddr_in dest) {
  char ip[INET_ADDRSTRLEN];
  if (!dest.sin_port || (ntohl(dest.sin_addr.s_addr) >> 24) == 127 ||
      !inet_ntop(AF_INET, &dest.sin_addr, ip, sizeof ip))
    return false;
  unsigned port = ntohs(dest.sin_port);
  int n = snprintf(s->target, sizeof s->target, "%s:%u",
                   port == 53 ? s->gateway->dns : ip, port);
  return n > 0 && (size_t)n < sizeof s->target;
}

int accept_flow(struct session *s) {
  struct sockaddr_in dest;
  socklen_t len = sizeof dest;
  int fd = accept4(s->control, NULL, NULL, SOCK_NONBLOCK);
  if (fd >= 0 && (getsockname(fd, (void *)&dest, &len) || !target(s, dest))) {
    close(fd);
    return -1;
  }
  return fd;
}

static bool same(struct sockaddr_in a, struct sockaddr_in b) {
  return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}

// Preserve both ends of the original tuple, even when DNS changes destination.
size_t intercept(struct session *s, uint8_t *data, uint32_t *id, uint64_t now) {
  struct sockaddr_in peer, dest = {0};
  struct iovec vec = {data, MESSAGE};
  alignas(struct cmsghdr) char control[CMSG_SPACE(sizeof dest)];
  struct msghdr msg = {.msg_name = &peer,
                       .msg_namelen = sizeof peer,
                       .msg_control = control,
                       .msg_controllen = sizeof control,
                       .msg_iov = &vec,
                       .msg_iovlen = 1};
  ssize_t n = recvmsg(s->udp, &msg, 0);
  if (n <= 0 || (msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC)))
    return 0;
  struct cmsghdr *h = CMSG_FIRSTHDR(&msg);
  if (!h || h->cmsg_level != IPPROTO_IP || h->cmsg_type != IP_ORIGDSTADDR ||
      h->cmsg_len != CMSG_LEN(sizeof dest))
    return 0;
  memcpy(&dest, CMSG_DATA(h), sizeof dest);
  if (!target(s, dest))
    return 0;
  struct gateway *g = s->gateway;
  struct mapping *slot = g->routes;
  for (size_t i = 0; i < 256; i++) {
    struct mapping *m = &g->routes[i];
    if (m->id && same(m->peer, peer) && same(m->dest, dest)) {
      slot = m;
      break;
    }
    if (m->last < slot->last)
      slot = m;
  }
  if (!slot->id || !same(slot->peer, peer) || !same(slot->dest, dest) ||
      now - slot->last >= 60) {
    if (!++g->serial)
      ++g->serial;
    *slot = (struct mapping){.peer = peer, .dest = dest, .id = g->serial};
  }
  slot->last = now;
  *id = slot->id;
  g->upload += (size_t)n;
  return (size_t)n;
}

void deliver(struct session *s, uint32_t id, const char *addr,
             const uint8_t *data, size_t n, uint64_t now) {
  for (size_t i = 0; i < 256; i++) {
    struct mapping *m = &s->gateway->routes[i];
    if (!id || m->id != id || now - m->last >= 60)
      continue;
    if (!target(s, m->dest) || strcmp(s->target, addr) != 0)
      return;
    int fd = endpoint(SOCK_DGRAM, &m->dest, false);
    if (fd >= 0) {
      if (sendto(fd, data, n, 0, (void *)&m->peer, sizeof m->peer) ==
          (ssize_t)n) {
        s->gateway->download += n;
        m->last = now;
      }
      close(fd);
    }
    return;
  }
}
