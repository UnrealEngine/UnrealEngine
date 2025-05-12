// Copyright Epic Games, Inc. All Rights Reserved.

#include <winsock2.h>
#include <stdint.h>

extern int unix_get_tcp_info(int fd, void *buf, int *len);

#define WINE_FD_MASK 0x7fffffffU // Wine encodes an FD as SOCKET = fd | 0x80000000

INT WINAPI GetLinuxTcpInfo(SOCKET s, void *buf, INT *len)
{
    int fd = (int)((uintptr_t)s & WINE_FD_MASK);
    return unix_get_tcp_info(fd, buf, len);
}
