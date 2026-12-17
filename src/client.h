#pragma once
#include <netinet/in.h>
#include <stddef.h>
#include <stdint.h>

enum { ADDRESS = 2048, MESSAGE = 4096, FLOWS = 64 };
struct mapping {
  struct sockaddr_in peer, dest;
  uint32_t id;
  uint64_t last;
};
struct gateway {
  struct mapping routes[256];
  uint32_t serial;
  const char *dns;
  uint64_t upload, download, started;
};
struct session {
  struct gateway *gateway;
  int control, udp;
  struct sockaddr_in peer;
  char target[ADDRESS + 1];
  const char *host, *port, *name, *auth, *ca;
};

int negotiate(struct session *s);
int reply(struct session *s, uint8_t status);
size_t udp_read(struct session *s, uint8_t *data);
void udp_reply(struct session *s, const char *addr, const uint8_t *data,
               size_t n);
int relay(struct session *s);
int transparent(struct session *s, uint16_t port, const char *dns);
int accept_flow(struct session *s);
size_t intercept(struct session *s, uint8_t *data, uint32_t *id, uint64_t now);
void deliver(struct session *s, uint32_t id, const char *addr,
             const uint8_t *data, size_t n, uint64_t now);
