#ifndef SH4CC_NETINET_IN_H
#define SH4CC_NETINET_IN_H
#include <sys/socket.h>
#define INADDR_ANY 0u
#define INADDR_LOOPBACK 0x7f000001u
struct in_addr { unsigned int s_addr; };
struct sockaddr_in {
    unsigned short sin_family;
    unsigned short sin_port;
    struct in_addr sin_addr;
    char sin_zero[8];
};
/* This runtime targets big-endian SH4A only. */
#define htons(x) ((unsigned short)(x))
#define ntohs(x) ((unsigned short)(x))
#define htonl(x) ((unsigned int)(x))
#define ntohl(x) ((unsigned int)(x))
#endif
