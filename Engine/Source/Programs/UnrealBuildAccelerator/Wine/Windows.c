// Copyright Epic Games, Inc. All Rights Reserved.

#include <winsock2.h>
#include <stdint.h>

NTSYSAPI NTSTATUS CDECL wine_server_handle_to_fd( HANDLE handle, unsigned int access, int *unix_fd, unsigned int *options );

extern int unix_get_tcp_info(int fd, void *buf, int *len);

INT WINAPI GetLinuxTcpInfo(SOCKET s, void *buf, INT *len)
{
	int fd = -1;
	wine_server_handle_to_fd((HANDLE)s, 0, &fd, NULL);
    return unix_get_tcp_info(fd, buf, len);
}
