#pragma once

// Included by Boost.Asio, missing in libnx. Also defines other socket declarations that
// Asio needs and libnx does not have: they compile, but these features do not work.

#include <net/if.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>

#ifndef SA_RESTART
#define SA_RESTART 0
#endif

#ifndef SA_NOCLDWAIT
#define SA_NOCLDWAIT 0
#endif

struct sockaddr_un
{
	sa_family_t sun_family;
	char sun_path[108];
};

struct ipv6_mreq
{
	struct in6_addr ipv6mr_multiaddr;
	unsigned int ipv6mr_interface;
};

static inline char * if_indextoname(unsigned int index, char * name)
{
	(void)index;
	(void)name;
	return NULL;
}

static inline unsigned int if_nametoindex(const char * name)
{
	(void)name;
	return 0;
}
