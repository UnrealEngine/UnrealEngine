// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Trace/DataStream.h"
#include "DataStreamInternal.h"

#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/Event.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Logging/LogCategory.h"
#include "Sockets.h"

#include <atomic>

#if !PLATFORM_WINDOWS
#include <errno.h>
#include <poll.h>
#endif

DEFINE_LOG_CATEGORY(LogTraceData);

namespace UE {
namespace Trace {

namespace
{
	enum class EWaitResult
	{
		Ready,
		Timeout,
		Error,
	};

	/**
	 * Waits up to TimeoutMs for a socket to have something to read: data, a connection, or the end of the stream. On Linux
	 * and Mac with poll(), which takes any descriptor (select() writes past its fd_set for one of FD_SETSIZE or more); an
	 * interrupted wait counts as a timeout.
	 */
	template <typename HandleType>
	EWaitResult WaitForReadable(HandleType Handle, int32 TimeoutMs)
	{
#if PLATFORM_WINDOWS
		fd_set ReadFds;
		FD_ZERO(&ReadFds);
		FD_SET(Handle, &ReadFds);
		timeval Timeout;
		Timeout.tv_sec = TimeoutMs / 1000;
		Timeout.tv_usec = (TimeoutMs % 1000) * 1000;
		const int Ret = select((int)Handle + 1, &ReadFds, nullptr, nullptr, &Timeout);
#else
		pollfd Fd;
		Fd.fd = Handle;
		Fd.events = POLLIN;
		Fd.revents = 0;
		const int Ret = poll(&Fd, 1, TimeoutMs);
		if (Ret < 0 && errno == EINTR)
		{
			return EWaitResult::Timeout;
		}
		if (Ret > 0 && (Fd.revents & POLLNVAL) != 0)
		{
			return EWaitResult::Error;
		}
#endif
		return Ret < 0 ? EWaitResult::Error : (Ret == 0 ? EWaitResult::Timeout : EWaitResult::Ready);
	}
}

//--------------------------------------------------------------------
// FFileDataStream
//--------------------------------------------------------------------

FFileDataStream::FFileDataStream()
	: Handle(nullptr)
	, Remaining(0)
{
}

FFileDataStream::~FFileDataStream()
{
}

bool FFileDataStream::Open(const TCHAR* Path, bool bAllowWrite)
{
	Handle.Reset(FPlatformFileManager::Get().GetPlatformFile().OpenRead(Path, bAllowWrite));
	if (Handle == nullptr)
	{
		return false;
	}
	Remaining = Handle->Size();
	return true;
}

int32 FFileDataStream::Read(void* Data, uint32 Size)
{
	if (Handle == nullptr)
	{
		return -1;
	}

	if (Remaining <= 0)
	{
		return 0;
	}

	if (Size > Remaining)
	{
		Size = static_cast<uint32>(Remaining);
	}
	Remaining -= Size;

	if (!Handle->Read((uint8*)Data, Size))
	{
		Close();
		return -1;
	}

	return Size;
}

void FFileDataStream::Close()
{
	Handle.Reset();
}


//--------------------------------------------------------------------
// FTraceDataStream
//--------------------------------------------------------------------

FTraceDataStream::FTraceDataStream(asio::ip::tcp::socket& InSocket)
: Socket(MoveTemp(InSocket))
{
	asio::socket_base::receive_buffer_size RecvBufferSize(4 << 20);
	Socket.set_option(RecvBufferSize);
}

FTraceDataStream::~FTraceDataStream()
{
	FTraceDataStream::Close();
}

bool FTraceDataStream::IsOpen() const
{
	return Socket.is_open();
}

void FTraceDataStream::Close()
{
	// Read closes the socket at the end of the stream or on an error, and the stream's owner and destructor close it
	// again. The error_code overloads: the others throw where asio is built with exceptions.
	if (!Socket.is_open())
	{
		return;
	}
	asio::error_code ErrorCode;
	Socket.shutdown(asio::ip::tcp::socket::shutdown_receive, ErrorCode);
	Socket.close(ErrorCode);
}

int32 FTraceDataStream::Read(void* Dest, uint32 DestSize)
{
	while (true)
	{
		// Checked before every wait, since another thread can close the stream (a session that stops does): a closed
		// socket has no descriptor, and poll() skips one that is not valid and times out instead of failing.
		if (!Socket.is_open())
		{
			return -1;
		}

		// Waits in 1 s steps; each wait has a timeout of its own.
		const EWaitResult Wait = WaitForReadable(Socket.native_handle(), 1000);
		if (Wait == EWaitResult::Error)
		{
			Close();
			return -1;
		}
		if (Wait == EWaitResult::Timeout)
		{
			continue;
		}

		asio::error_code ErrorCode;
		size_t BytesRead = Socket.read_some(asio::buffer(Dest, DestSize), ErrorCode);
		if (ErrorCode)
		{
			Close();
			return -1;
		}

		return int32(BytesRead);
	}
}

//--------------------------------------------------------------------
// FDirectSocketContext
//--------------------------------------------------------------------

/**
* Small utility class to avoid exposing the asio types in the public
* header.
*/
struct FDirectSocketContext
{
	FDirectSocketContext()
		: Context(1)
		, Acceptor(Context)
	{}

	asio::io_context Context;
	asio::ip::tcp::acceptor Acceptor;

	/**
	 * Tells the listening thread to stop waiting for a connection. The thread waits in short waits and checks it between
	 * them, and again once it has taken a connection, so stopping never relies on closing the acceptor under a blocked accept(), which does not wake it on
	 * every platform (on Mac it can wait forever).
	 */
	std::atomic<bool> bStopListening = false;
};

//--------------------------------------------------------------------
// FDirectSocketStream
//--------------------------------------------------------------------

FDirectSocketStream::FDirectSocketStream()
	: ConnectionEvent(FPlatformProcess::GetSynchEventFromPool(true))
{
	AsioContext = MakeUnique<FDirectSocketContext>();
}

FDirectSocketStream::FDirectSocketStream(TUniquePtr<FArchiveFileWriterGeneric>&& InFileWriter)
	: FileWriter(MoveTemp(InFileWriter)),
	ConnectionEvent(FPlatformProcess::GetSynchEventFromPool(true))

{
	AsioContext = MakeUnique<FDirectSocketContext>();
}

FDirectSocketStream::~FDirectSocketStream()
{
	StopListening();

	InternalStream.Reset();
	AsioContext.Reset();

	// The listening thread, which triggers it, has returned.
	FPlatformProcess::ReturnSynchEventToPool(ConnectionEvent);
	ConnectionEvent = nullptr;
}

void FDirectSocketStream::StopListening()
{
	if (AsioContext)
	{
		AsioContext->bStopListening = true;
	}

	// The listening thread returns within one of its select() calls. The acceptor is closed once it has: closing it
	// under the thread's wait is what could hang.
	if (ListeningThread)
	{
		ListeningThread->WaitForCompletion();
		ListeningThread.Reset();
	}

	if (AsioContext)
	{
		AsioContext->Acceptor.close();
	}
}

uint16 FDirectSocketStream::StartListening(uint16 Port)
{
	// A stream that was stopped can listen again.
	if (AsioContext)
	{
		AsioContext->bStopListening = false;
	}
	// It is ready again once it has the next connection, not because of one it had before.
	ConnectionEvent->Reset();
	if (Port == 0)
	{
		Port = DefaultPort;
	}
	// Try to bind the default port. If that is busy move to next candidate
	const uint16 FirstPort = Port;
	bool bIsListening = CreateSocket(Port);
	for (int32 Attempts = 0; !bIsListening && Attempts < MaxPortAttempts && Port < MAX_uint16; ++Attempts)
	{
		++Port;
		bIsListening = CreateSocket(Port);
	}
	if (!bIsListening)
	{
		UE_LOGF(LogTraceData, Error, "Failed to listen for a direct trace connection on any port from %u to %u", FirstPort, Port);
		return 0;
	}

	// We cannot block on this thread or on the analysis thread (supports cancellation), create
	// a short-lived thread for the blocking accept call.
	ListeningThread = TUniquePtr<FRunnableThread>(FRunnableThread::Create(this, TEXT("FDirectSocketStreamListener")));
	UE_LOGF(LogTraceData, Log, "Started listening thread for direct trace connection on port %u", Port);

	return Port;
}

bool FDirectSocketStream::CreateSocket(uint16 Port)
{
	using asio::ip::tcp;

	asio::error_code ErrorCode;
	tcp::acceptor Acceptor(AsioContext->Context);

#if PLATFORM_WINDOWS
	DWORD Flags = WSA_FLAG_NO_HANDLE_INHERIT|WSA_FLAG_OVERLAPPED;
	SOCKET Socket = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, Flags);
	Acceptor.assign(tcp::v4(), Socket, ErrorCode);
#else
	Acceptor.open(tcp::v4(), ErrorCode);
#endif
	if (ErrorCode)
	{
		UE_LOGF(LogTraceData, Error, "Failed to open acceptor: '%s'", ErrorCode.message().c_str());
		return false;
	}

	// Reuse address to avoid locking up port
	asio::socket_base::reuse_address reuse_option(true);
	Acceptor.set_option(reuse_option);

	// Setup endpoint for port on any address
	tcp::endpoint Endpoint(tcp::v4(), uint16(Port));

	Acceptor.bind(Endpoint, ErrorCode);
	if (ErrorCode)
	{
		UE_LOGF(LogTraceData, Error, "Failed to bind socket on port %u: '%s'", Port, ErrorCode.message().c_str());
		return false;
	}

	Acceptor.listen(MaxQueuedConnections, ErrorCode);
	if (ErrorCode)
	{
		UE_LOGF(LogTraceData, Error, "Failed to listen on port %u: '%s'", Port, ErrorCode.message().c_str());
		return false;
	}

	AsioContext->Acceptor = MoveTemp(Acceptor);
	return true;
}

void FDirectSocketStream::Accept()
{
	using asio::ip::tcp;
	if (!AsioContext.IsValid())
	{
		return;
	}

	// Non-blocking, so that accept() cannot block when the connection that the wait reported is gone by then. With
	// enable_connection_aborted, accept() reports a connection aborted before it was taken: asio otherwise waits for the
	// next connection, with no timeout, and the stop flag could not end that wait.
	asio::error_code ErrorCode;
	AsioContext->Acceptor.non_blocking(true, ErrorCode);
	if (!ErrorCode)
	{
		AsioContext->Acceptor.set_option(asio::socket_base::enable_connection_aborted(true), ErrorCode);
	}
	if (ErrorCode)
	{
		UE_LOGF(LogTraceData, Error, "Failed to set up the listening socket, error: %u.", ErrorCode.value());
		return;
	}

	const auto ListenHandle = AsioContext->Acceptor.native_handle();
	tcp::socket Socket(AsioContext->Context);
	while (true)
	{
		if (AsioContext->bStopListening)
		{
			return;
		}

		const EWaitResult Wait = WaitForReadable(ListenHandle, 100);
		if (Wait == EWaitResult::Error)
		{
			UE_LOGF(LogTraceData, Error, "Failed to wait for a direct trace connection.");
			return;
		}
		if (Wait == EWaitResult::Timeout)
		{
			continue;
		}

		AsioContext->Acceptor.accept(Socket, ErrorCode);
		// Nothing to take after all, or a connection that went away before it was taken: wait for the next one.
		bool bRetry = ErrorCode == asio::error::would_block || ErrorCode == asio::error::try_again || ErrorCode == asio::error::interrupted
			|| ErrorCode == asio::error::connection_aborted || ErrorCode == asio::error::connection_reset;
#if defined(EPROTO)
		bRetry = bRetry || ErrorCode.value() == EPROTO;
#endif
		if (bRetry)
		{
			continue;
		}
		if (ErrorCode)
		{
			UE_LOGF(LogTraceData, Error, "Failed accept sockets connection, error: %u.", ErrorCode.value());
			return;
		}
		break;
	}

	// A connection taken once the stop is asked for is closed, not handed to the reader of the stream, which the stop
	// closes.
	if (AsioContext->bStopListening)
	{
		Socket.close(ErrorCode);
		return;
	}

	// The accepted socket can inherit the listening socket's non-blocking mode (on Windows and Mac); reads expect a
	// blocking one.
	Socket.non_blocking(false, ErrorCode);

#if PLATFORM_WINDOWS
	SetHandleInformation(HANDLE(SOCKET(Socket.native_handle())), HANDLE_FLAG_INHERIT, 0);
#endif

	{
		const auto Address = Socket.remote_endpoint().address();
		TStringBuilder<16> RemoteAddress;
		RemoteAddress << ANSI_TO_TCHAR(Address.to_string().c_str());
		UE_LOGF(LogTraceData, Log, "Accepted direct trace connection from %ls", RemoteAddress.ToString());
	}

	AsioContext->Acceptor.close();
	InternalStream = MakeUnique<FTraceDataStream>(Socket);
	ConnectionEvent->Trigger();
}

bool FDirectSocketStream::BindToExistingConnection(FSocket&& ExistingConnectedSocket)
{
	using asio::ip::tcp;

	// Take over the existing connection by releasing it
	UPTRINT NativeSocket = ExistingConnectedSocket.ReleaseNativeSocket();
	tcp::socket AsioSocket(AsioContext->Context);

	// Assign it to our internal asio representation
	asio::error_code ErrorCode;
	AsioSocket.assign(tcp::v4(), NativeSocket, ErrorCode);

	if (ErrorCode)
	{
		UE_LOGF(LogTraceData, Error, "%s: Failed to bind ASIO socket from FSocket connection, error: %u.", __func__, ErrorCode.value());
		return false;
	}

	// mimic behavior that we just completed the connection
	InternalStream = MakeUnique<FTraceDataStream>(AsioSocket);
	ConnectionEvent->Trigger();

	return true;
}

uint32 FDirectSocketStream::Run()
{
	// Listening thread entry point. We currently only accept the first connection
	// so the thread will exit immediately after.
	Accept();
	return 0;
}

void FDirectSocketStream::Stop()
{
	if (AsioContext)
	{
		// The listening thread checks this between its select() calls; StopListening closes the acceptor once the
		// thread has returned.
		AsioContext->bStopListening = true;
	}
}

bool FDirectSocketStream::WaitUntilReady()
{
	// The event is manual reset: the stream stays ready once it has a connection. The caller polls this in a loop that
	// also checks for cancellation, so the wait is short.
	return ConnectionEvent->Wait(FTimespan::FromMilliseconds(100), true);
}

int32 FDirectSocketStream::Read(void* Data, uint32 Size)
{
	if (!InternalStream)
	{
		// Treat trying to read the stream before it's ready as an error
		return -1;
	}

	const int32 BytesRead = InternalStream->Read(Data, Size);

	if (BytesRead > 0 && FileWriter.IsValid() && !FileWriter->IsError())
	{
		FileWriter->Serialize(Data, BytesRead);
	}

	return BytesRead;
}

void FDirectSocketStream::Close()
{
	StopListening();

	if (InternalStream)
	{
		InternalStream->Close();
	}

	if (FileWriter.IsValid())
	{
		FileWriter->Close();
		FileWriter.Reset();
	}
}

} // namespace Trace
} // namespace UE
