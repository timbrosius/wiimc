#pragma once
// the Wii's socket calls on a PC (they return -errno)
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <unistd.h>
#define net_fcntl fcntl
#define net_setsockopt setsockopt
#define net_gethostbyname gethostbyname
#define IOS_O_NONBLOCK O_NONBLOCK
