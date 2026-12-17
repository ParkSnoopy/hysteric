#pragma once
#include <netinet/in.h>
#include <stddef.h>
#include <stdint.h>

enum { ADDRESS = 2048, MESSAGE = 4096 };
struct session {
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
