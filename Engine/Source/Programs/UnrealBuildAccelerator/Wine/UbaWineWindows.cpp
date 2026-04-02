// Copyright Epic Games, Inc. All Rights Reserved.

#define PLATFORM_WINDOWS 1
#define PLATFORM_MAC 0
#define PLATFORM_LINUX 0

#include <winsock2.h>
#include <stdint.h>
#include <unistd.h>
#include <stdbool.h>
#include <stdio.h>
#include "../Core/Public/UbaBase.h"
#include "../Common/Public/UbaSocket.h"
#include "../Core/Public/UbaFileMapping.h"

// NOTE, README
// Must use "WINAPI" on function and add Windows.def


extern "C" NTSYSAPI NTSTATUS CDECL wine_server_handle_to_fd( HANDLE handle, unsigned int access, int *unix_fd, unsigned int *options );

extern int UnixGetsockopt(int fd, int level, int optname, char* optval, int* optlen);
extern int UnixSetsockopt(int fd, int level, int optname, char* optval, int optlen);
extern int UnixGetTcpInfo(int fd, void* buf, int* len);
//extern bool UnixGetTcpAutoTuning(int* outReadMin, int* outReadDefault, int* outReadMax, int* outWriteMin, int* outWriteDefault, int* outWriteMax);

extern "C" INT WINAPI GetLinuxTcpInfo(SOCKET s, void* buf, INT* len)
{
	int fd = -1;
	if (wine_server_handle_to_fd((HANDLE)s, 0, &fd, NULL) != 0)
		return -1;
	int res = UnixGetTcpInfo(fd, buf, len);
	close(fd);
	return res;
}

int UNIX_IPPROTO_TCP = 6;
int TCP_CONGESTION = 13;

extern "C" bool WINAPI GetCongestionAlgorithm(SOCKET s, char* out, int outCapacity)
{
	int fd = -1;
	if (wine_server_handle_to_fd((HANDLE)s, 0, &fd, NULL) != 0)
		return -1;
	int res = UnixGetsockopt(fd, UNIX_IPPROTO_TCP, TCP_CONGESTION, out, &outCapacity);
	close(fd);
	return res == 0;
}

extern "C" bool WINAPI SetCongestionAlgorithm(SOCKET s, char* value, int valuelen)
{
	int fd = -1;
	if (wine_server_handle_to_fd((HANDLE)s, 0, &fd, NULL) != 0)
		return -1;
	int res = UnixSetsockopt(fd, UNIX_IPPROTO_TCP, TCP_CONGESTION, value, valuelen);
	close(fd);
	return res == 0;
}


extern "C" bool WINAPI GetTcpAutoTuning(int* outReadMin, int* outReadDefault, int* outReadMax, int* outWriteMin, int* outWriteDefault, int* outWriteMax)
{
	return false;//UnixGetTcpAutoTuning(outReadMin, outReadDefault, outReadMax, outWriteMin, outWriteDefault, outWriteMax);
}

extern "C" uba::Socket WINAPI SocketCreate(int family, int type, int protocol)
{
	return uba::SocketCreate(family, type, protocol);
}
extern "C" int WINAPI SocketConnect(uba::Socket s, const sockaddr* addr, unsigned int addrSize, bool isBlocking)
{
	return uba::SocketConnect(s, addr, addrSize, isBlocking);
}
extern "C" int WINAPI SocketClose(uba::Socket s)
{
	return uba::SocketClose(s);
}
extern "C" int WINAPI SocketSetBlocking(uba::Socket s, bool blocking)
{
	return uba::SocketSetBlocking(s, blocking);
}
extern "C" int WINAPI SocketReuseAddr(uba::Socket s)
{
	return uba::SocketReuseAddr(s);
}
extern "C" int WINAPI SocketBind(uba::Socket s, const sockaddr* addr, unsigned int addrSize)
{
	return uba::SocketBind(s, addr, addrSize);
}
extern "C" int WINAPI SocketListen(uba::Socket s)
{
	return uba::SocketListen(s);
}
extern "C" int WINAPI SocketSetKeepAlive(uba::Socket s, int keepAliveTime, int keepAliveTimeInterval)
{
	return uba::SocketSetKeepAlive(s, keepAliveTime, keepAliveTimeInterval);
}
extern "C" int WINAPI SocketSetNoDelay(uba::Socket s)
{
	return uba::SocketSetNoDelay(s);
}
extern "C" int WINAPI SocketSetLinger(uba::Socket s, int lingerSeconds)
{
	return uba::SocketSetLinger(s, lingerSeconds);
}
extern "C" int WINAPI SocketSetTimeout(uba::Socket s, int timeoutMs)
{
	return uba::SocketSetTimeout(s, timeoutMs);
}
extern "C" int WINAPI SocketSetRecvBuf(uba::Socket s, int size)
{
	return uba::SocketSetRecvBuf(s, size);
}
extern "C" int WINAPI SocketSetSendBuf(uba::Socket s, int size)
{
	return uba::SocketSetSendBuf(s, size);
}
extern "C" int WINAPI SocketSetPriority(uba::Socket s)
{
	return uba::SocketSetPriority(s);
}
extern "C" int WINAPI SocketPoll(uba::Socket s, int events, int timeoutMs, int* outRevents)
{
	return uba::SocketPoll(s, events, timeoutMs, outRevents);
}
extern "C" uba::Socket WINAPI SocketAccept(uba::Socket s, sockaddr* outAddr, int addrLen)
{
	return uba::SocketAccept(s, outAddr, addrLen);
}
extern "C" int WINAPI SocketRecv(uba::Socket s, void* data, int len)
{
	return uba::SocketRecv(s, data, len);
}
extern "C" int WINAPI SocketRecv2(uba::Socket s, uba::RecvBuf* bufs, int bufCount)
{
	return uba::SocketRecv2(s, bufs, bufCount);
}
extern "C" int WINAPI SocketSend(uba::Socket s, uba::SendBuf* bufs, int bufCount)
{
	return uba::SocketSend(s, bufs, bufCount);
}
extern "C" bool WINAPI SocketShouldPoll(bool* outRetry)
{
	return uba::SocketShouldPoll(outRetry);
}
extern "C" int WINAPI SocketCheckConnect(uba::Socket s, bool* outTimedOut)
{
	return uba::SocketCheckConnect(s, outTimedOut);
}
extern "C" int WINAPI SocketShutdown(uba::Socket s)
{
	return uba::SocketShutdown(s);
}
extern "C" int WINAPI SocketGetCongestionAlgorithm(uba::Socket s, char* out, int outCapacity)
{
	return uba::SocketGetCongestionAlgorithm(s, out, outCapacity);
}
extern "C" int WINAPI SocketGetRecvBuf(uba::Socket s, int& outSize)
{
	return uba::SocketGetRecvBuf(s, outSize);
}
extern "C" int WINAPI SocketGetSendBuf(uba::Socket s, int& outSize)
{
	return uba::SocketGetSendBuf(s, outSize);
}
