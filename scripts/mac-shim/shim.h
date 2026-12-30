/* What the host tests need from Linux and macOS lacks.  Only for tests on a Mac:
 * cc -I scripts/mac-shim -include scripts/mac-shim/shim.h, see scripts/mutate.py. */
#ifndef MAC_SHIM_H
#define MAC_SHIM_H
#include <crt_externs.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define st_mtim st_mtimespec
#define environ (*_NSGetEnviron())
#ifndef DAC_GUARD_TEST   /* its made-up device has this clock */
#define CLOCK_BOOTTIME CLOCK_MONOTONIC
#endif
#define SYS_getdents64 0
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

/* Linux takes these two as part of the socket type. */
#define SOCK_NONBLOCK 0x10000
#define SOCK_CLOEXEC 0x20000
static inline int shim_flags(int fd, int type) {
    int one = 1;
    if (fd < 0) return fd;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
    fcntl(fd, F_SETFL, (type & SOCK_NONBLOCK) ? O_NONBLOCK : 0);
    if (type & SOCK_CLOEXEC) fcntl(fd, F_SETFD, FD_CLOEXEC);
    return fd;
}
static inline int shim_socket(int domain, int type, int proto) {
    return shim_flags(socket(domain, type & 0xffff, proto), type);
}
static inline int shim_socketpair(int domain, int type, int proto, int *v) {
    int r = socketpair(domain, type & 0xffff, proto, v);
    if (r == 0) {
        shim_flags(v[0], type);
        shim_flags(v[1], type);
    }
    return r;
}
static inline int accept4(int fd, struct sockaddr *a, socklen_t *len, int type) {
    return shim_flags(accept(fd, a, len), type);
}
#define socket(domain, type, proto) shim_socket(domain, type, proto)
#define socketpair(domain, type, proto, v) shim_socketpair(domain, type, proto, v)
#endif
