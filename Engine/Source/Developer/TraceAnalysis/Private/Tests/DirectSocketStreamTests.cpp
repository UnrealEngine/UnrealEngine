// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Asio.h"
#include "Async/Async.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/FileManagerGeneric.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

#include "Trace/DataStream.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#else
#include <time.h>
#endif

namespace UE::Trace::Tests
{

static const TCHAR* const DirectSocketStreamTestBaseName = TEXT("UnrealInsights.UnitTest.TraceAnalysis.DirectSocketStream.");

////////////////////////////////////////////////////////////////////////////////////////////////////
// UE::Trace::FDirectSocketStream
//
// The stream Unreal Insights and other tools listen on for a trace sent directly to them (Trace.Send to <host>:<port>).
// The tests connect to it over the loopback interface, as a traced process would.
////////////////////////////////////////////////////////////////////////////////////////////////////

namespace DirectSocketStreamTestHelpers
{
	/** CPU time the calling thread has used so far, in seconds; negative when it cannot be read. */
	static double GetCurrentThreadCpuSeconds()
	{
#if PLATFORM_WINDOWS
		FILETIME CreationTime, ExitTime, KernelTime, UserTime;
		if (!::GetThreadTimes(::GetCurrentThread(), &CreationTime, &ExitTime, &KernelTime, &UserTime))
		{
			return -1.0;
		}
		auto ToSeconds = [](const FILETIME& Time)
		{
			return double((uint64(Time.dwHighDateTime) << 32) | uint64(Time.dwLowDateTime)) * 1e-7;
		};
		return ToSeconds(KernelTime) + ToSeconds(UserTime);
#else
		timespec Time;
		if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &Time) != 0)
		{
			return -1.0;
		}
		return double(Time.tv_sec) + double(Time.tv_nsec) * 1e-9;
#endif
	}

	/** Connects a client socket to Port on the loopback interface; null when it cannot. */
	static FSocket* ConnectToLoopback(uint16 Port)
	{
		ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		if (!SocketSubsystem)
		{
			return nullptr;
		}
		FSocket* Socket = SocketSubsystem->CreateSocket(NAME_Stream, TEXT("DirectSocketStreamTest"), FNetworkProtocolTypes::IPv4);
		if (!Socket)
		{
			return nullptr;
		}
		TSharedRef<FInternetAddr> Address = SocketSubsystem->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		Address->SetLoopbackAddress();
		Address->SetPort(Port);
		if (!Socket->Connect(*Address))
		{
			SocketSubsystem->DestroySocket(Socket);
			return nullptr;
		}
		return Socket;
	}

	static void DestroySocket(FSocket* Socket)
	{
		if (Socket)
		{
			Socket->Close();
			ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Socket);
		}
	}

	/** Waits up to TimeoutSeconds for the stream to accept its connection. */
	static bool WaitUntilConnected(UE::Trace::IInDataStream& Stream, double TimeoutSeconds)
	{
		const double EndTime = FPlatformTime::Seconds() + TimeoutSeconds;
		while (!Stream.WaitUntilReady())
		{
			if (FPlatformTime::Seconds() > EndTime)
			{
				return false;
			}
			FPlatformProcess::Sleep(0.01f);
		}
		return true;
	}

	static bool SendAll(FSocket& Socket, const uint8* Data, int32 Size)
	{
		while (Size > 0)
		{
			int32 BytesSent = 0;
			if (!Socket.Send(Data, Size, BytesSent) || BytesSent <= 0)
			{
				return false;
			}
			Data += BytesSent;
			Size -= BytesSent;
		}
		return true;
	}

	/**
	 * Closes the stream through IInDataStream when bCloseFirst, as a reader of the stream closes it, then destroys it, on
	 * a thread of its own: a stop that hangs fails the test instead of hanging the run. The seconds it took, or a
	 * negative value when it had not returned within TimeoutSeconds; the stream is left to that thread then.
	 */
	static double TimedStop(TUniquePtr<UE::Trace::FDirectSocketStream>&& Stream, bool bCloseFirst, double TimeoutSeconds)
	{
		UE::Trace::FDirectSocketStream* StreamToStop = Stream.Release();
		const double StartTime = FPlatformTime::Seconds();
		TFuture<void> Stop = Async(EAsyncExecution::Thread, [StreamToStop, bCloseFirst]()
		{
			if (bCloseFirst)
			{
				static_cast<UE::Trace::IInDataStream&>(*StreamToStop).Close();
			}
			delete StreamToStop;
		});
		if (!Stop.WaitFor(FTimespan::FromSeconds(TimeoutSeconds)))
		{
			return -1.0;
		}
		return FPlatformTime::Seconds() - StartTime;
	}

	/** Binds and listens on Port so that no other socket can bind it; false when it cannot. */
	static bool OccupyPort(asio::ip::tcp::acceptor& Acceptor, uint16 Port)
	{
		using asio::ip::tcp;

		asio::error_code ErrorCode;
		Acceptor.open(tcp::v4(), ErrorCode);
#if PLATFORM_WINDOWS
		if (!ErrorCode)
		{
			Acceptor.set_option(asio::detail::socket_option::boolean<SOL_SOCKET, SO_EXCLUSIVEADDRUSE>(true), ErrorCode);
		}
#endif
		if (!ErrorCode)
		{
			Acceptor.bind(tcp::endpoint(tcp::v4(), Port), ErrorCode);
		}
		if (!ErrorCode)
		{
			Acceptor.listen(1, ErrorCode);
		}
		if (ErrorCode)
		{
			asio::error_code CloseErrorCode;
			Acceptor.close(CloseErrorCode);
			return false;
		}
		return true;
	}

	/** What the reader thread of the idle-read test saw. */
	struct FIdleReadResult
	{
		TArray<uint8> FirstData;
		TArray<uint8> SecondData;
		int32 EndRead = 1;
		double IdleCpuSeconds = -1.0;
	};
} // namespace DirectSocketStreamTestHelpers

////////////////////////////////////////////////////////////////////////////////////////////////////
// Stopping a listener that never got a connection returns at once. The listening thread waits in accept(); closing the
// acceptor under it does not wake it on every platform, and on Mac the stop could wait forever.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDirectSocketStreamStopWithoutConnectionTest, FString(DirectSocketStreamTestBaseName) + TEXT("StopWithoutConnection"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FDirectSocketStreamStopWithoutConnectionTest::RunTest(const FString& Parameters)
{
	using namespace DirectSocketStreamTestHelpers;

	// Long enough for the listening thread to be in its wait for a connection when the stop comes.
	constexpr float ListenSeconds = 0.3f;
	constexpr double StopTimeoutSeconds = 10.0;
	const auto StopMessage = [](const TCHAR* What, double StopSeconds)
	{
		return StopSeconds < 0.0
			? FString::Printf(TEXT("%s had not returned after %.0f s (less than 2 s expected)"), What, StopTimeoutSeconds)
			: FString::Printf(TEXT("%s took %.2f s (less than 2 s expected)"), What, StopSeconds);
	};

	// Closed through IInDataStream, as a reader of the stream closes it.
	{
		TUniquePtr<UE::Trace::FDirectSocketStream> Stream = MakeUnique<UE::Trace::FDirectSocketStream>();
		const uint16 Port = Stream->StartListening();
		if (!TestNotEqual(TEXT("Listening port"), Port, uint16(0)))
		{
			return false;
		}
		TestFalse(TEXT("Ready without a connection"), static_cast<UE::Trace::IInDataStream&>(*Stream).WaitUntilReady());
		FPlatformProcess::Sleep(ListenSeconds);

		const double StopSeconds = TimedStop(MoveTemp(Stream), /*bCloseFirst*/ true, StopTimeoutSeconds);
		AddInfo(FString::Printf(TEXT("Close and destroy without a connection: %.3f s"), StopSeconds));
		TestTrue(StopMessage(TEXT("Close and destroy without a connection"), StopSeconds), StopSeconds >= 0.0 && StopSeconds < 2.0);
	}

	// Destroyed while listening.
	{
		TUniquePtr<UE::Trace::FDirectSocketStream> Stream = MakeUnique<UE::Trace::FDirectSocketStream>();
		const uint16 Port = Stream->StartListening();
		if (!TestNotEqual(TEXT("Listening port"), Port, uint16(0)))
		{
			return false;
		}
		FPlatformProcess::Sleep(ListenSeconds);

		const double StopSeconds = TimedStop(MoveTemp(Stream), /*bCloseFirst*/ false, StopTimeoutSeconds);
		AddInfo(FString::Printf(TEXT("Destroy without a connection: %.3f s"), StopSeconds));
		TestTrue(StopMessage(TEXT("Destroy without a connection"), StopSeconds), StopSeconds >= 0.0 && StopSeconds < 2.0);
	}

	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// A read that waits while the sender is idle sleeps instead of spinning, the bytes read are those sent, and the file
// given to the stream holds them once it is closed. Read waits for data in 1 s steps; with select() on Linux, which sets
// the timeout to the time not slept, a timeout set once made every wait after the first idle second return at once.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDirectSocketStreamIdleReadTest, FString(DirectSocketStreamTestBaseName) + TEXT("IdleRead"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FDirectSocketStreamIdleReadTest::RunTest(const FString& Parameters)
{
	using namespace DirectSocketStreamTestHelpers;

	constexpr float IdleSeconds = 2.5f;
	const TArray<uint8> FirstData = { 'T', 'R', 'C', '2' };
	const TArray<uint8> SecondData = { 1, 2, 3, 4, 5, 6, 7, 8 };

	const FString FilePath = FPaths::CreateTempFilename(FPlatformProcess::UserTempDir(), TEXT("DirectSocketStreamTest"), TEXT(".utrace"));
	IFileHandle* FileHandle = FPlatformFileManager::Get().GetPlatformFile().OpenWrite(*FilePath);
	if (!TestNotNull(TEXT("Output file"), FileHandle))
	{
		return false;
	}
	TUniquePtr<UE::Trace::FDirectSocketStream> Stream = MakeUnique<UE::Trace::FDirectSocketStream>(MakeUnique<FArchiveFileWriterGeneric>(FileHandle, *FilePath, 0));
	UE::Trace::IInDataStream& InStream = *Stream;

	const uint16 Port = Stream->StartListening();
	FSocket* Client = Port != 0 ? ConnectToLoopback(Port) : nullptr;
	if (!TestNotNull(TEXT("Client connected"), Client) || !TestTrue(TEXT("Stream ready"), WaitUntilConnected(InStream, 5.0)))
	{
		DestroySocket(Client);
		InStream.Close();
		IFileManager::Get().Delete(*FilePath);
		return false;
	}

	// The reader holds nothing of this frame but the stream, which outlives it (released below only once it has
	// returned), and the event, returned to the pool only then too.
	FEvent* FirstDataRead = FPlatformProcess::GetSynchEventFromPool(true);
	const int32 FirstSize = FirstData.Num();
	const int32 SecondSize = SecondData.Num();
	TFuture<FIdleReadResult> Reader = Async(EAsyncExecution::Thread, [&InStream, FirstSize, SecondSize, FirstDataRead]()
	{
		FIdleReadResult Result;
		uint8 Buffer[64];
		// False once a read fails: the stream is closed then, and is not read again.
		auto ReadInto = [&InStream, &Buffer](TArray<uint8>& Out, int32 Size)
		{
			while (Out.Num() < Size)
			{
				const int32 BytesRead = InStream.Read(Buffer, sizeof(Buffer));
				if (BytesRead <= 0)
				{
					return false;
				}
				Out.Append(Buffer, BytesRead);
			}
			return true;
		};

		const bool bFirstRead = ReadInto(Result.FirstData, FirstSize);
		// Taken before the signal, which starts the sender's idle time: the next read waits through all of it.
		const double CpuBefore = GetCurrentThreadCpuSeconds();
		FirstDataRead->Trigger();
		if (!bFirstRead)
		{
			return Result;
		}

		const bool bSecondRead = ReadInto(Result.SecondData, SecondSize);
		const double CpuAfter = GetCurrentThreadCpuSeconds();
		if (CpuBefore >= 0.0 && CpuAfter >= 0.0)
		{
			Result.IdleCpuSeconds = CpuAfter - CpuBefore;
		}

		if (bSecondRead)
		{
			Result.EndRead = InStream.Read(Buffer, sizeof(Buffer));
		}
		return Result;
	});

	TestTrue(TEXT("First data sent"), SendAll(*Client, FirstData.GetData(), FirstData.Num()));
	TestTrue(TEXT("First data read within 5 s"), FirstDataRead->Wait(FTimespan::FromSeconds(5.0)));

	FPlatformProcess::Sleep(IdleSeconds);
	TestTrue(TEXT("Second data sent"), SendAll(*Client, SecondData.GetData(), SecondData.Num()));
	DestroySocket(Client);

	if (!TestTrue(TEXT("Reader finished within 10 s"), Reader.WaitFor(FTimespan::FromSeconds(10.0))))
	{
		// The reader still uses the stream and the event: leave them rather than free them under it.
		[[maybe_unused]] UE::Trace::FDirectSocketStream* LeakedStream = Stream.Release();
		return false;
	}
	FPlatformProcess::ReturnSynchEventToPool(FirstDataRead);
	const FIdleReadResult Result = Reader.Get();

	TestTrue(TEXT("First data read"), Result.FirstData == FirstData);
	TestTrue(TEXT("Second data read"), Result.SecondData == SecondData);
	TestTrue(FString::Printf(TEXT("Read after the sender closed returned %d (end of stream: 0 or less)"), Result.EndRead), Result.EndRead <= 0);
	AddInfo(FString::Printf(TEXT("CPU time of a read that waited %.1f s: %.3f s"), IdleSeconds, Result.IdleCpuSeconds));
	// Well below what a busy loop gets in that time even on a slow or throttled machine; an idle read gets about 0.
	TestTrue(FString::Printf(TEXT("CPU time of a read that waited %.1f s: %.3f s (less than 0.2 s expected)"), IdleSeconds, Result.IdleCpuSeconds),
		Result.IdleCpuSeconds >= 0.0 && Result.IdleCpuSeconds < 0.2);

	InStream.Close();
	Stream.Reset();

	TArray<uint8> FileData;
	TestTrue(TEXT("Output file read"), FFileHelper::LoadFileToArray(FileData, *FilePath));
	TArray<uint8> Expected = FirstData;
	Expected.Append(SecondData);
	TestTrue(FString::Printf(TEXT("Output file holds the %d bytes read (%d bytes)"), Expected.Num(), FileData.Num()), FileData == Expected);
	IFileManager::Get().Delete(*FilePath);

	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// With the requested port busy, the stream listens on the next free one of the ports it tries, the last of them
// included, and reports the port it listens on; with all of them busy it reports 0.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDirectSocketStreamBusyPortsTest, FString(DirectSocketStreamTestBaseName) + TEXT("BusyPorts"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FDirectSocketStreamBusyPortsTest::RunTest(const FString& Parameters)
{
	using namespace DirectSocketStreamTestHelpers;

	constexpr int32 PortsTried = 17;
	constexpr int32 FirstBasePort = 50000;
	constexpr int32 LastBasePort = 60000;
	constexpr int32 BasePortStep = 100;

	asio::io_context Context(1);
	TArray<TUniquePtr<asio::ip::tcp::acceptor>> Occupiers;
	uint16 BasePort = 0;
	for (int32 Candidate = FirstBasePort; Candidate <= LastBasePort && BasePort == 0; Candidate += BasePortStep)
	{
		Occupiers.Reset();
		for (int32 Index = 0; Index < PortsTried; ++Index)
		{
			TUniquePtr<asio::ip::tcp::acceptor> Occupier = MakeUnique<asio::ip::tcp::acceptor>(Context);
			if (!OccupyPort(*Occupier, uint16(Candidate + Index)))
			{
				break;
			}
			Occupiers.Add(MoveTemp(Occupier));
		}
		if (Occupiers.Num() == PortsTried)
		{
			BasePort = uint16(Candidate);
		}
	}
	if (!TestNotEqual(FString::Printf(TEXT("%d free consecutive ports between %d and %d"), PortsTried, FirstBasePort, LastBasePort + PortsTried - 1), BasePort, uint16(0)))
	{
		return false;
	}

	AddExpectedErrorPlain(TEXT("Failed to bind socket on port"), EAutomationExpectedErrorFlags::Contains, 0);
	AddExpectedErrorPlain(TEXT("Failed to listen for a direct trace connection"), EAutomationExpectedErrorFlags::Contains, 1);

	{
		TUniquePtr<UE::Trace::FDirectSocketStream> Stream = MakeUnique<UE::Trace::FDirectSocketStream>();
		const uint16 Port = Stream->StartListening(BasePort);
		TestEqual(FString::Printf(TEXT("Port listened on with ports %u to %u busy"), BasePort, BasePort + PortsTried - 1), int32(Port), 0);
	}

	Occupiers.Pop();

	{
		TUniquePtr<UE::Trace::FDirectSocketStream> Stream = MakeUnique<UE::Trace::FDirectSocketStream>();
		const uint16 Port = Stream->StartListening(BasePort);
		const uint16 LastPort = uint16(BasePort + PortsTried - 1);
		TestEqual(FString::Printf(TEXT("Port listened on with ports %u to %u busy"), BasePort, LastPort - 1), int32(Port), int32(LastPort));
		FSocket* Client = Port == LastPort ? ConnectToLoopback(LastPort) : nullptr;
		TestNotNull(FString::Printf(TEXT("Client connected to port %u"), LastPort), Client);
		DestroySocket(Client);
	}

	return true;
}

} // namespace UE::Trace::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
