/* What libssh2's build would find on ESP-IDF (newlib and lwIP), in place
 * of the header its CMake writes from libssh2_config_cmake.h.in. Sockets
 * are non-blocking through fcntl's O_NONBLOCK; waits are the caller's
 * (hal_ssh.c), so select() is only there for libssh2's blocking mode,
 * which is not used. */
#define HAVE_UNISTD_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_SYS_SELECT_H 1
#define HAVE_SYS_UIO_H 1
#define HAVE_SYS_IOCTL_H 1
#define HAVE_SYS_TIME_H 1
#define HAVE_ARPA_INET_H 1
#define HAVE_NETINET_IN_H 1
#define HAVE_O_NONBLOCK 1
#define HAVE_FIONBIO 1
