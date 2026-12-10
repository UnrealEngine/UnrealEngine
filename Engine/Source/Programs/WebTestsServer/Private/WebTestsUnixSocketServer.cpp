// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WebTestsUnixSocketServer.h"
#include "Containers/Array.h"
#include "Containers/StringConv.h"
#include "Containers/StringView.h"
#include "HAL/FileManager.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Logging/LogMacros.h"
#include "Misc/CString.h"
#include "Misc/Paths.h"
#include "Misc/StringBuilder.h"
#include "Templates/UniquePtr.h"
#include <atomic>

#if PLATFORM_WINDOWS
	#include "Windows/AllowWindowsPlatformTypes.h"
	#include <winsock2.h>
	#include <afunix.h>
	#include "Windows/HideWindowsPlatformTypes.h"
#else
	#include <errno.h>
	#include <sys/select.h>
	#include <sys/socket.h>
	#include <sys/stat.h>
	#include <sys/time.h>
	#include <sys/un.h>
	#include <unistd.h>
#endif

DEFINE_LOG_CATEGORY_STATIC(LogWebTestsUnixSocket, Log, All);

namespace UE::WebTestsServer::UnixSocket
{
#if PLATFORM_WINDOWS
	using FNativeSocket = SOCKET;
	constexpr FNativeSocket InvalidSocket = INVALID_SOCKET;

	void CloseNativeSocket(FNativeSocket Socket)
	{
		closesocket(Socket);
	}

	int32 GetLastSocketError()
	{
		return WSAGetLastError();
	}
#else
	using FNativeSocket = int;
	constexpr FNativeSocket InvalidSocket = -1;

	void CloseNativeSocket(FNativeSocket Socket)
	{
		close(Socket);
	}

	int32 GetLastSocketError()
	{
		return errno;
	}
#endif

	/** Most bytes read while looking for the end of the request headers. */
	constexpr int32 MaxRequestHeadBytes = 32 * 1024;

	/** A client that stops sending mid-request must not block the next one, as connections are served one at a time. */
	constexpr int32 ReceiveTimeoutMs = 5000;

	/** How long the accept loop waits before checking whether it was asked to stop. */
	constexpr int32 AcceptPollIntervalMs = 100;

	const FAnsiStringView RoutePrefix = "/webtests/unixsockettests/";

#if PLATFORM_WINDOWS
	/** IO_REPARSE_TAG_AF_UNIX, which older Windows SDKs do not define. */
	constexpr DWORD AfUnixReparseTag = 0x80000023;
#endif

	/**
	 * Removes a socket file left by an earlier run, which would make bind fail. Anything else at the path is kept, so a
	 * mistyped -unix_socket_path cannot delete a regular file.
	 */
	void RemoveSocketFile(const FString& NativePath)
	{
#if PLATFORM_WINDOWS
		// An AF_UNIX socket file is a reparse point with its own tag.
		WIN32_FIND_DATAW FindData;
		const HANDLE FindHandle = FindFirstFileW(*NativePath, &FindData);
		if (FindHandle == INVALID_HANDLE_VALUE)
		{
			return;
		}
		FindClose(FindHandle);
		if ((FindData.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && FindData.dwReserved0 == AfUnixReparseTag && !DeleteFileW(*NativePath))
		{
			UE_LOGF(LogWebTestsUnixSocket, Warning, "Failed to remove socket file %ls: error %u", *NativePath, GetLastError());
		}
#else
		// IFileManager skips it here: the POSIX FileExists only accepts regular files.
		const FTCHARToUTF8 NativePathUtf8(*NativePath);
		struct stat FileInfo;
		if (lstat(NativePathUtf8.Get(), &FileInfo) == 0 && S_ISSOCK(FileInfo.st_mode) && unlink(NativePathUtf8.Get()) != 0)
		{
			UE_LOGF(LogWebTestsUnixSocket, Warning, "Failed to remove socket file %ls: errno %d", *NativePath, errno);
		}
#endif
	}

	void SetReceiveTimeout(FNativeSocket Socket)
	{
#if PLATFORM_WINDOWS
		const DWORD TimeoutMs = ReceiveTimeoutMs;
		setsockopt(Socket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&TimeoutMs), sizeof(TimeoutMs));
#else
		timeval Timeout;
		Timeout.tv_sec = ReceiveTimeoutMs / 1000;
		Timeout.tv_usec = (ReceiveTimeoutMs % 1000) * 1000;
		setsockopt(Socket, SOL_SOCKET, SO_RCVTIMEO, &Timeout, sizeof(Timeout));
#endif
	}

	void DisableSigPipe(FNativeSocket Socket)
	{
#if defined(SO_NOSIGPIPE)
		const int Enable = 1;
		setsockopt(Socket, SOL_SOCKET, SO_NOSIGPIPE, &Enable, sizeof(Enable));
#endif
	}

	bool SendAll(FNativeSocket Socket, FAnsiStringView Data)
	{
#if defined(MSG_NOSIGNAL)
		const int SendFlags = MSG_NOSIGNAL;
#else
		const int SendFlags = 0;
#endif
		while (!Data.IsEmpty())
		{
			const int32 NumSent = send(Socket, Data.GetData(), Data.Len(), SendFlags);
			if (NumSent <= 0)
			{
				return false;
			}
			Data.RightChopInline(NumSent);
		}
		return true;
	}

	/** Returns the value of the Content-Length header in the request head, or 0 when it has none. */
	int64 ParseContentLength(FAnsiStringView RequestHead)
	{
		const FAnsiStringView HeaderName = "\r\ncontent-length:";
		const int32 HeaderIndex = RequestHead.Find(HeaderName, 0, ESearchCase::IgnoreCase);
		if (HeaderIndex == INDEX_NONE)
		{
			return 0;
		}

		FAnsiStringView Value = RequestHead.RightChop(HeaderIndex + HeaderName.Len());
		int32 LineEnd = INDEX_NONE;
		if (Value.FindChar('\r', LineEnd))
		{
			Value.LeftInline(LineEnd);
		}
		Value.TrimStartAndEndInline();
		return FCStringAnsi::Atoi64(*WriteToAnsiString<32>(Value));
	}

	/** Serves one request on the connection. The caller closes it. */
	void HandleConnection(FNativeSocket Socket)
	{
		SetReceiveTimeout(Socket);
		DisableSigPipe(Socket);

		TArray<ANSICHAR> Received;
		int32 HeadEnd = INDEX_NONE;
		while (HeadEnd == INDEX_NONE)
		{
			if (Received.Num() >= MaxRequestHeadBytes)
			{
				UE_LOGF(LogWebTestsUnixSocket, Warning, "Request head larger than %d bytes, closing the connection", MaxRequestHeadBytes);
				return;
			}

			ANSICHAR Buffer[4096];
			const int32 NumReceived = recv(Socket, Buffer, sizeof(Buffer), 0);
			if (NumReceived <= 0)
			{
				UE_LOGF(LogWebTestsUnixSocket, Log, "Connection closed or timed out before the end of the request head (%d bytes received, recv %d, error %d)",
					Received.Num(), NumReceived, NumReceived < 0 ? GetLastSocketError() : 0);
				return;
			}
			Received.Append(Buffer, NumReceived);
			HeadEnd = FAnsiStringView(Received.GetData(), Received.Num()).Find("\r\n\r\n");
		}

		const FAnsiStringView RequestHead(Received.GetData(), HeadEnd + 2);

		// Read the whole body before answering: closing a socket with unread data resets the connection on some
		// platforms, and the client could then lose the response.
		const int64 ContentLength = ParseContentLength(RequestHead);
		int64 NumBodyBytesLeft = ContentLength - (Received.Num() - (HeadEnd + 4));
		while (NumBodyBytesLeft > 0)
		{
			ANSICHAR Buffer[4096];
			const int32 NumReceived = recv(Socket, Buffer, sizeof(Buffer), 0);
			if (NumReceived <= 0)
			{
				UE_LOGF(LogWebTestsUnixSocket, Log, "Connection closed or timed out with %lld body bytes still missing (recv %d, error %d)",
					static_cast<long long>(NumBodyBytesLeft), NumReceived, NumReceived < 0 ? GetLastSocketError() : 0);
				return;
			}
			NumBodyBytesLeft -= NumReceived;
		}
		const int64 NumBodyBytesReceived = ContentLength - NumBodyBytesLeft;

		// Request line: METHOD SP TARGET SP VERSION
		int32 RequestLineEnd = INDEX_NONE;
		RequestHead.FindChar('\r', RequestLineEnd);
		const FAnsiStringView RequestLine = RequestHead.Left(RequestLineEnd);
		int32 MethodEnd = INDEX_NONE;
		int32 TargetEnd = INDEX_NONE;
		RequestLine.FindChar(' ', MethodEnd);
		RequestLine.FindLastChar(' ', TargetEnd);

		FAnsiStringView Method;
		FAnsiStringView Target;
		if (MethodEnd != INDEX_NONE && TargetEnd > MethodEnd)
		{
			Method = RequestLine.Left(MethodEnd);
			Target = RequestLine.Mid(MethodEnd + 1, TargetEnd - MethodEnd - 1);
			int32 QueryStart = INDEX_NONE;
			if (Target.FindChar('?', QueryStart))
			{
				Target.LeftInline(QueryStart);
			}
		}

		const bool bIsSupportedMethod = Method.Equals("GET", ESearchCase::CaseSensitive) || Method.Equals("POST", ESearchCase::CaseSensitive)
			|| Method.Equals("PUT", ESearchCase::CaseSensitive) || Method.Equals("DELETE", ESearchCase::CaseSensitive);
		FAnsiStringView Param;
		if (Target.StartsWith(RoutePrefix, ESearchCase::CaseSensitive))
		{
			Param = Target.RightChop(RoutePrefix.Len());
			if (Param.EndsWith('/'))
			{
				Param.LeftChopInline(1);
			}
		}

		int32 SlashIndex = INDEX_NONE;
		const bool bIsRouteMatched = bIsSupportedMethod && !Param.IsEmpty() && !Param.FindChar('/', SlashIndex);
		const FAnsiStringView Body = bIsRouteMatched ? Param : FAnsiStringView("Not Found");
		TAnsiStringBuilder<512> Response;
		Response << "HTTP/1.1 " << (bIsRouteMatched ? "200 OK" : "404 Not Found") << "\r\n"
			<< "Content-Type: text/plain\r\n"
			<< "Content-Length: " << Body.Len() << "\r\n"
			<< "X-Request-Body-Length: " << NumBodyBytesReceived << "\r\n"
			<< "Connection: close\r\n\r\n"
			<< Body;

		if (bIsRouteMatched)
		{
			UE_LOGF(LogWebTestsUnixSocket, Verbose, "%.*hs %.*hs -> 200", Method.Len(), Method.GetData(), Target.Len(), Target.GetData());
		}
		else
		{
			UE_LOGF(LogWebTestsUnixSocket, Log, "%.*hs %.*hs -> 404", Method.Len(), Method.GetData(), Target.Len(), Target.GetData());
		}

		if (!SendAll(Socket, Response.ToView()))
		{
			UE_LOGF(LogWebTestsUnixSocket, Log, "Failed to send the response to %.*hs %.*hs (error %d)",
				Method.Len(), Method.GetData(), Target.Len(), Target.GetData(), GetLastSocketError());
		}
	}

	/** Accepts connections and serves them one at a time, which is all the client test needs. */
	class FUnixSocketServerThread final : public FRunnable
	{
	public:
		explicit FUnixSocketServerThread(FNativeSocket InListenSocket)
			: ListenSocket(InListenSocket)
		{
		}

		virtual ~FUnixSocketServerThread() override
		{
			CloseNativeSocket(ListenSocket);
		}

		virtual uint32 Run() override
		{
			while (!bStopRequested.load(std::memory_order_relaxed))
			{
				fd_set ReadSet;
				FD_ZERO(&ReadSet);
				FD_SET(ListenSocket, &ReadSet);
				timeval Timeout;
				Timeout.tv_sec = 0;
				Timeout.tv_usec = AcceptPollIntervalMs * 1000;

				// The first argument is ignored on Windows.
				const int NumReady = select(static_cast<int>(ListenSocket + 1), &ReadSet, nullptr, nullptr, &Timeout);
				if (NumReady <= 0)
				{
					continue;
				}

				const FNativeSocket ClientSocket = accept(ListenSocket, nullptr, nullptr);
				if (ClientSocket == InvalidSocket)
				{
					UE_LOGF(LogWebTestsUnixSocket, Log, "accept failed (error %d)", GetLastSocketError());
					continue;
				}
				HandleConnection(ClientSocket);
				CloseNativeSocket(ClientSocket);
			}
			return 0;
		}

		virtual void Stop() override
		{
			bStopRequested.store(true, std::memory_order_relaxed);
		}

	private:
		FNativeSocket ListenSocket;
		std::atomic<bool> bStopRequested = false;
	};

	static TUniquePtr<FUnixSocketServerThread> GServer;
	static FRunnableThread* GServerThread = nullptr;
	static FString GSocketPath;
#if PLATFORM_WINDOWS
	static bool bGWinsockStarted = false;
#endif
}

bool StartUnixSocketServer(const FString& SocketPath)
{
	using namespace UE::WebTestsServer::UnixSocket;

	FString NativePath = FPaths::ConvertRelativePathToFull(SocketPath);
	FPaths::MakePlatformFilename(NativePath);

	sockaddr_un Address = {};
	Address.sun_family = AF_UNIX;
	const FTCHARToUTF8 NativePathUtf8(*NativePath);
	if (NativePathUtf8.Length() >= static_cast<int32>(sizeof(Address.sun_path)))
	{
		UE_LOGF(LogWebTestsUnixSocket, Error, "Unix socket path is longer than %d bytes, pass a shorter one with -unix_socket_path=: %ls",
			static_cast<int32>(sizeof(Address.sun_path)) - 1, *NativePath);
		return false;
	}
	FMemory::Memcpy(Address.sun_path, NativePathUtf8.Get(), NativePathUtf8.Length());

#if PLATFORM_WINDOWS
	// Not left to the socket subsystem: nothing guarantees it initialized Winsock before this runs.
	WSADATA WsaData;
	const int StartupResult = WSAStartup(MAKEWORD(2, 2), &WsaData);
	if (StartupResult != 0)
	{
		UE_LOGF(LogWebTestsUnixSocket, Error, "WSAStartup failed: %d", StartupResult);
		return false;
	}
	bGWinsockStarted = true;
#endif

	IFileManager::Get().MakeDirectory(*FPaths::GetPath(NativePath), /*Tree=*/true);
	RemoveSocketFile(NativePath);

	const FNativeSocket ListenSocket = socket(AF_UNIX, SOCK_STREAM, 0);
	if (ListenSocket == InvalidSocket)
	{
		UE_LOGF(LogWebTestsUnixSocket, Error, "Failed to create a Unix domain socket, the OS may not support them (error %d)", GetLastSocketError());
		StopUnixSocketServer();
		return false;
	}

	if (bind(ListenSocket, reinterpret_cast<const sockaddr*>(&Address), sizeof(Address)) != 0)
	{
		UE_LOGF(LogWebTestsUnixSocket, Error, "Failed to bind Unix socket %ls (error %d)", *NativePath, GetLastSocketError());
		CloseNativeSocket(ListenSocket);
		StopUnixSocketServer();
		return false;
	}
	GSocketPath = NativePath;

	if (listen(ListenSocket, SOMAXCONN) != 0)
	{
		UE_LOGF(LogWebTestsUnixSocket, Error, "Failed to listen on Unix socket %ls (error %d)", *NativePath, GetLastSocketError());
		CloseNativeSocket(ListenSocket);
		StopUnixSocketServer();
		return false;
	}

	GServer = MakeUnique<FUnixSocketServerThread>(ListenSocket);
	GServerThread = FRunnableThread::Create(GServer.Get(), TEXT("WebTestsUnixSocketServer"), 0, TPri_Normal);
	if (GServerThread == nullptr)
	{
		UE_LOGF(LogWebTestsUnixSocket, Error, "Failed to start the Unix socket server thread");
		StopUnixSocketServer();
		return false;
	}

	UE_LOGF(LogWebTestsUnixSocket, Display, "Listening on Unix socket %ls (pass -web_server_unix_socket=\"%ls\" to WebTests)", *NativePath, *NativePath);
	return true;
}

void StopUnixSocketServer()
{
	using namespace UE::WebTestsServer::UnixSocket;

	if (GServerThread != nullptr)
	{
		// Calls FUnixSocketServerThread::Stop and waits for Run to return.
		GServerThread->Kill(true);
		delete GServerThread;
		GServerThread = nullptr;
	}
	GServer.Reset();

	if (!GSocketPath.IsEmpty())
	{
		RemoveSocketFile(GSocketPath);
		GSocketPath.Empty();
	}

#if PLATFORM_WINDOWS
	if (bGWinsockStarted)
	{
		WSACleanup();
		bGWinsockStarted = false;
	}
#endif
}
