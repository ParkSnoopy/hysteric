#include "client.h"
#include <errno.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

static_assert(ATOMIC_INT_LOCK_FREE == 2);
static atomic_int active;

static void reap(int) {
  // POSIX permits errno access when the handler restores it before return.
  // NOLINTNEXTLINE(bugprone-signal-handler,cert-sig30-c)
  int saved = errno;
  while (waitpid(-1, NULL, WNOHANG) > 0)
    --active;
  errno = saved;
}

static int port_number(const char *str) {
  char *end;
  long port = strtol(str, &end, 10);
  return *end || port < 1 || port > 65535 ? 0 : (int)port;
}

int main(int argc, char **argv) {
  bool gateway = argc > 1 && !strcmp(argv[1], "--tproxy");
  const char *dns = NULL;
  if (gateway && argc >= 3) {
    dns = argv[2];
    argv += 2;
    argc -= 2;
  }
  const char *auth = getenv("HYSTERIC_AUTH");
  if (argc < 4 || argc > 6 || !auth || !*auth || strlen(auth) > 4096 ||
      strpbrk(auth, "\r\n") || !port_number(argv[2]) || !port_number(argv[3])) {
    (void)fputs("Set HYSTERIC_AUTH. Usage: hysteric [--tproxy DNS_IPV4] HOST "
                "PORT LOCAL_PORT [TLS_NAME [CA_FILE]]\n",
                stderr);
    return 2;
  }

  struct session s = {.udp = -1,
                      .host = argv[1],
                      .port = argv[2],
                      .name = argc > 4 ? argv[4] : argv[1],
                      .auth = auth,
                      .ca = argc > 5 ? argv[5]
                                     : "/etc/ssl/certs/ca-certificates.crt"};
  if (signal(SIGPIPE, SIG_IGN) == SIG_ERR) {
    perror("SIGPIPE");
    return 1;
  }
  if (gateway)
    return transparent(&s, (uint16_t)port_number(argv[3]), dns);
  struct sockaddr_in addr = {.sin_family = AF_INET,
                             .sin_port = htons((uint16_t)port_number(argv[3])),
                             .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  int yes = 1;
  if (fd < 0 || setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes) ||
      bind(fd, (void *)&addr, sizeof addr) || listen(fd, 64)) {
    perror("SOCKS5 listen");
    return 1;
  }
  if (signal(SIGCHLD, reap) == SIG_ERR) {
    perror("SIGCHLD");
    return 1;
  }
  pid_t parent = getpid();
  for (;;) {
    s.control = accept(fd, NULL, NULL);
    if (s.control < 0) {
      if (errno == EINTR)
        continue;
      perror("accept");
      return 1;
    }
    if (active < 64) {
      ++active;
      pid_t pid = fork();
      if (!pid) {
        close(fd);
        if (prctl(PR_SET_PDEATHSIG, SIGTERM) || getppid() != parent)
          return 1;
        alarm(15);
        if (negotiate(&s))
          return 1;
        return relay(&s);
      }
      if (pid < 0) {
        --active;
        perror("fork");
      }
    }
    close(s.control);
  }
}
