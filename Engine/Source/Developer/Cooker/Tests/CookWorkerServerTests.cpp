// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Cooker/CookWorkerServer.h"

#include "CompactBinaryTCP.h"
#include "Cooker/CookCoordinator.h"
#include "Cooker/CookDirector.h"
#include "Cooker/CookSockets.h"
#include "Cooker/DefaultCookHost.h"
#include "CookTestProject.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeExit.h"
#include "Sockets.h"
#include "TestHarness.h"

#include <atomic>

namespace UE::Cook
{

// Puts a server into the states that the launch and the connection of a worker process give it.
class FCookWorkerServerTestAccess
{
public:
	static void WaitForConnect(FCookWorkerServer& Server)
	{
		Server.SendToState(FCookWorkerServer::EConnectStatus::WaitForConnect);
	}

	static void Connect(FCookWorkerServer& Server, FSocket* Socket)
	{
		Server.Socket = Socket;
		Server.SendToState(FCookWorkerServer::EConnectStatus::Connected);
	}

	// The server looks for the process of its worker once a second; this makes the next tick look.
	static void CheckProcessInNextTick(FCookWorkerServer& Server)
	{
		Server.ConnectTestStartTimeSeconds = 0.;
	}

	static void Disconnect(FCookWorkerServer& Server)
	{
		Server.SendToState(FCookWorkerServer::EConnectStatus::LostConnection);
	}
};

}

namespace UE::Cook::Tests
{

using namespace UE::CompactBinaryTCP;

static constexpr ECoordinatorThread Thread = ECoordinatorThread::SchedulerThread;

// A server for a worker that this process plays over a loopback connection.
class FTestWorker
{
public:
	FTestWorker()
	{
		Cooker.Initialize(ECookMode::CookByTheBook, ECookInitializationFlags::None);
		Coordinator = MakeUnique<FCookCoordinator>(Cooker, 2, true);
		Server = new FCookWorkerServer(*Coordinator, 0, FWorkerId::FromRemoteIndex(0));
		FCookWorkerServerTestAccess::WaitForConnect(*Server);
	}

	~FTestWorker()
	{
		FCookWorkerServerTestAccess::Disconnect(*Server);
		Sockets::CloseSocket(WorkerSocket);
	}

	void Connect()
	{
		int32 Port = 0;
		TSharedPtr<FInternetAddr> Address;
		FString Authority;
		FString Error;
		FSocket* ListenSocket = Sockets::CreateListenSocket(Port, Address, Authority, TEXT("CookWorkerServerTests"), Error);
		INFO(TCHAR_TO_UTF8(*Error));
		REQUIRE(ListenSocket);
		ON_SCOPE_EXIT{ Sockets::CloseSocket(ListenSocket); };

		TSharedPtr<FInternetAddr> ServerAddress = Sockets::GetAddressFromStringWithPort(Authority);
		REQUIRE(ServerAddress);
		WorkerSocket = Sockets::ConnectToHost(*ServerAddress, TEXT("CookWorkerServerTests"));
		REQUIRE(WorkerSocket);

		bool bPending = false;
		REQUIRE(ListenSocket->WaitForPendingConnection(bPending, FTimespan::FromSeconds(30)));
		REQUIRE(bPending);
		FSocket* ServerSocket = ListenSocket->Accept(TEXT("CookWorkerServerTests"));
		REQUIRE(ServerSocket);
		ServerSocket->SetNonBlocking(true);
		FCookWorkerServerTestAccess::Connect(*Server, ServerSocket);
	}

	// Ticks the server until the worker has received this many messages, and then once more for any it should not get.
	TArray<FMarshalledMessage> Receive(int32 NumExpected)
	{
		TArray<FMarshalledMessage> Received;
		const double EndTime = FPlatformTime::Seconds() + 30.;
		bool bLastTick = false;
		while (!bLastTick)
		{
			bLastTick = Received.Num() >= NumExpected || FPlatformTime::Seconds() > EndTime;
			Server->TickCommunication(Thread);
			FPlatformProcess::Sleep(0.01f);
			TArray<FMarshalledMessage> Messages;
			REQUIRE(TryReadPacket(WorkerSocket, ReceiveBuffer, Messages) == EConnectionStatus::Okay);
			Received.Append(MoveTemp(Messages));
		}
		return Received;
	}

private:
	FDefaultCookHost Host;
	FCookDirector Cooker{ Host };
	TUniquePtr<FCookCoordinator> Coordinator;

public:
	// Declared after what it has references to
	TRefCountPtr<FCookWorkerServer> Server;

private:
	FSocket* WorkerSocket = nullptr;
	FReceiveBuffer ReceiveBuffer;
};

static int32 GetHeartbeatNumber(const FMarshalledMessage& Message)
{
	FHeartbeatMessage Heartbeat;
	REQUIRE(Message.MessageType == FHeartbeatMessage::MessageType);
	REQUIRE(Heartbeat.TryRead(Message.Object));
	return Heartbeat.HeartbeatNumber;
}

static const FGuid QueuedMessageType(TEXT("5E0C7A1D4B6F4C0E9A3B2D8F71C6E054"));

static FMarshalledMessage MakeQueuedMessage()
{
	FCbWriter Writer;
	Writer.BeginObject();
	Writer.EndObject();
	return FMarshalledMessage{ QueuedMessageType, Writer.Save().AsObject() };
}

// Catches: a heartbeat lost before the worker connects, which an empty cook then waits 30 seconds for; and one that
// overtakes the messages it is a fence for.
TEST_CASE("Cooker::CookWorkerServer::A worker gets the latest heartbeat from before it connected, after the queued messages", "[Cooker]")
{
	FTestWorker Worker;
	Worker.Server->SignalHeartbeat(Thread, 0);
	Worker.Server->AppendMessage(MakeQueuedMessage(), Thread);
	Worker.Server->SignalHeartbeat(Thread, 1);

	SECTION("Connected before the next heartbeat")
	{
		Worker.Connect();
		const TArray<FMarshalledMessage> Messages = Worker.Receive(2);
		REQUIRE(Messages.Num() == 2);
		CHECK(Messages[0].MessageType == QueuedMessageType);
		CHECK(GetHeartbeatNumber(Messages[1]) == 1);

		// Sent once, and the next one goes out as usual
		Worker.Server->SignalHeartbeat(Thread, 2);
		const TArray<FMarshalledMessage> Next = Worker.Receive(1);
		REQUIRE(Next.Num() == 1);
		CHECK(GetHeartbeatNumber(Next[0]) == 2);
	}

	SECTION("A heartbeat signaled between the connection and the next tick also follows them")
	{
		Worker.Connect();
		Worker.Server->SignalHeartbeat(Thread, 2);
		const TArray<FMarshalledMessage> Messages = Worker.Receive(2);
		REQUIRE(Messages.Num() == 2);
		CHECK(Messages[0].MessageType == QueuedMessageType);
		CHECK(GetHeartbeatNumber(Messages[1]) == 2);
	}
}

// Catches: a cook that hangs because the messages wait for the reply to a heartbeat, and the heartbeat waits for them.
TEST_CASE("Cooker::CookWorkerServer::An abort before the worker connected does not hold back the heartbeat", "[Cooker]")
{
	FTestWorker Worker;
	Worker.Server->AbortAssignments({}, Thread, 0);
	Worker.Server->AppendMessage(MakeQueuedMessage(), Thread);
	Worker.Server->SignalHeartbeat(Thread, 1);
	Worker.Connect();

	const TArray<FMarshalledMessage> Messages = Worker.Receive(1);
	REQUIRE(Messages.Num() == 1);
	CHECK(GetHeartbeatNumber(Messages[0]) == 1);
}

// Catches: a server that waits for the reply to a kept heartbeat from a process that is gone.
TEST_CASE("Cooker::CookWorkerServer::A worker that exits before it connects is shut down although a heartbeat waits for it", "[Cooker]")
{
	FTestWorker Worker;
	Worker.Server->SignalHeartbeat(Thread, 0);
	CHECK_FALSE(Worker.Server->IsShuttingDown());

	FCookWorkerServerTestAccess::CheckProcessInNextTick(*Worker.Server);
	Worker.Server->TickCommunication(Thread);
	CHECK(Worker.Server->IsShutdownComplete());
	Worker.Server->SignalHeartbeat(Thread, 1);
	Worker.Server->TickCommunication(Thread);
	CHECK(Worker.Server->IsShutdownComplete());
}

// Catches: a coordinator that waits for a heartbeat from a worker that is never going to connect.
TEST_CASE("Cooker::CookWorkerServer::A multiprocess cook with nothing to do ends when its worker cannot start", "[Cooker]")
{
	class FNoWorkerHost : public FDefaultCookHost
	{
	public:
		FString GetCookWorkerExecutablePath() const override
		{
			return TEXT("/CookerTests/NoSuchExecutable");
		}
	};

	class FFailedLaunches final : public FOutputDevice
	{
	public:
		FFailedLaunches()
		{
			GLog->AddOutputDevice(this);
		}

		~FFailedLaunches() override
		{
			GLog->RemoveOutputDevice(this);
		}

		void Serialize(const TCHAR* Line, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			if (FCString::Strstr(Line, TEXT("Failed to create process for CookWorker")))
			{
				++Num;
			}
		}

		bool CanBeUsedOnMultipleThreads() const override
		{
			return true;
		}

		std::atomic<int32> Num = 0;
	};

	int32 ProcessCount = 1;
	const bool bHadProcessCount = GConfig->GetInt(TEXT("CookSettings"), TEXT("CookProcessCount"), ProcessCount, GEditorIni);
	GConfig->SetInt(TEXT("CookSettings"), TEXT("CookProcessCount"), 2, GEditorIni);
	ON_SCOPE_EXIT
	{
		if (bHadProcessCount)
		{
			GConfig->SetInt(TEXT("CookSettings"), TEXT("CookProcessCount"), ProcessCount, GEditorIni);
		}
		else
		{
			GConfig->RemoveKey(TEXT("CookSettings"), TEXT("CookProcessCount"), GEditorIni);
		}
	};

	// Any free port: another cook on this machine can have the default one, and then no worker is launched
	const FString OriginalCommandLine = FCommandLine::Get();
	FCommandLine::Append(TEXT(" -CookCoordinatorListenPort=0"));
	ON_SCOPE_EXIT { FCommandLine::Set(*OriginalCommandLine); };

	FNoWorkerHost Host;
	FCookTestProject Project;
	Project.Host = &Host;
	// Ticks here so that a cook that doesn't end fails the test
	Project.OnCookStarted = [](FCookDirector& Cooker)
	{
		const double EndTime = FPlatformTime::Seconds() + 20.;
		while (Cooker.IsCookByTheBookRunning() && FPlatformTime::Seconds() < EndTime)
		{
			Cooker.TickCookByTheBook(0.1f);
		}
		CHECK_FALSE(Cooker.IsCookByTheBookRunning());
		if (Cooker.IsCookByTheBookRunning())
		{
			Cooker.CancelCookByTheBook();
		}
	};
	FFailedLaunches FailedLaunches;
	CHECK(Project.Cook({}).IsEmpty());
	GLog->FlushThreadedLogs();
	CHECK(FailedLaunches.Num == 1);
}

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS
