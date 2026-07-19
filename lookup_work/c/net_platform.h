#pragma once

#ifdef _WIN32

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN

#include <winsock2.h>
#include <ws2tcpip.h>

#pragma comment(lib, "ws2_32.lib")

using socket_t = SOCKET;

#define CLOSE_SOCKET closesocket
#define INVALID_SOCKET_FD INVALID_SOCKET

#else

#include <sys/types.h>
#include <sys/socket.h>

#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#include <unistd.h>

#include <fcntl.h>
#include <errno.h>

using socket_t = int;

#define CLOSE_SOCKET close
#define INVALID_SOCKET_FD (-1)

#endif
