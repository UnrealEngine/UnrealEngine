// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "Misc/AutomationTest.h"
#include "Misc/Timespan.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

#include "Trace/ControlClient.h"

namespace UE::Trace::Tests
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// UE::Trace::FControlClient
//
// The client that sends trace commands (SendTo, WriteTo, Stop, ToggleChannels) to a traced process's control port.
////////////////////////////////////////////////////////////////////////////////////////////////////

// A command sent while the client is not connected is dropped: before the client connected, and after it disconnected.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlClientSendWhenNotConnectedTest, "UnrealInsights.UnitTest.TraceAnalysis.ControlClient.SendWhenNotConnected", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FControlClientSendWhenNotConnectedTest::RunTest(const FString& Parameters)
{
	{
		FControlClient Client;
		TestFalse(TEXT("A new client is not connected"), Client.IsConnected());
		Client.Send(TEXT("Stop"));
		Client.SendStop();
		TestFalse(TEXT("A client that never connected is still not connected after the sends"), Client.IsConnected());
	}

	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!TestNotNull(TEXT("Socket subsystem"), SocketSubsystem))
	{
		return false;
	}

	// A listener on the loopback interface, on a port the system picks. The connection completes in its backlog,
	// so it is never accepted.
	TSharedRef<FInternetAddr> ListenAddress = SocketSubsystem->CreateInternetAddr();
	ListenAddress->SetLoopbackAddress();
	ListenAddress->SetPort(0);
	FSocket* Listener = SocketSubsystem->CreateSocket(NAME_Stream, TEXT("ControlClientTestListener"), ListenAddress->GetProtocolType());
	if (!TestNotNull(TEXT("Listener socket"), Listener))
	{
		return false;
	}

	if (TestTrue(TEXT("The listener binds to the loopback interface"), Listener->Bind(*ListenAddress)) &&
		TestTrue(TEXT("The listener listens"), Listener->Listen(1)))
	{
		TSharedRef<FInternetAddr> ConnectAddress = SocketSubsystem->CreateInternetAddr();
		ConnectAddress->SetLoopbackAddress();
		ConnectAddress->SetPort(Listener->GetPortNo());

		FControlClient Client;
		if (TestTrue(TEXT("The client connects to the listener"), Client.Connect(*ConnectAddress)))
		{
			Client.Disconnect();
			TestFalse(TEXT("The client is not connected after Disconnect"), Client.IsConnected());
			Client.Send(TEXT("Stop"));
			Client.SendStop();
			TestFalse(TEXT("The client is still not connected after the sends"), Client.IsConnected());
		}
	}

	Listener->Close();
	SocketSubsystem->DestroySocket(Listener);
	return true;
}

// A command is sent whole up to 511 characters, the most the traced process's 512-byte command buffer takes with the
// line's end, and a longer one is not sent at all: the process would drop the control connection on it, and a command
// cut short would be another command (a WriteTo to a shorter path).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlClientCommandLengthTest, "UnrealInsights.UnitTest.TraceAnalysis.ControlClient.CommandLength", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FControlClientCommandLengthTest::RunTest(const FString& Parameters)
{
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!TestNotNull(TEXT("Socket subsystem"), SocketSubsystem))
	{
		return false;
	}

	// The traced process's side: a listener on the loopback interface, on a port the system picks.
	TSharedRef<FInternetAddr> ListenAddress = SocketSubsystem->CreateInternetAddr();
	ListenAddress->SetLoopbackAddress();
	ListenAddress->SetPort(0);
	FSocket* Listener = SocketSubsystem->CreateSocket(NAME_Stream, TEXT("ControlClientTestListener"), ListenAddress->GetProtocolType());
	if (!TestNotNull(TEXT("Listener socket"), Listener))
	{
		return false;
	}

	FSocket* Connection = nullptr;
	FControlClient Client;
	if (TestTrue(TEXT("The listener binds to the loopback interface"), Listener->Bind(*ListenAddress)) &&
		TestTrue(TEXT("The listener listens"), Listener->Listen(1)))
	{
		TSharedRef<FInternetAddr> ConnectAddress = SocketSubsystem->CreateInternetAddr();
		ConnectAddress->SetLoopbackAddress();
		ConnectAddress->SetPort(Listener->GetPortNo());

		if (TestTrue(TEXT("The client connects to the listener"), Client.Connect(*ConnectAddress)))
		{
			Connection = Listener->Accept(TEXT("ControlClientTestConnection"));
		}
	}

	if (TestNotNull(TEXT("The listener accepts the client's connection"), Connection))
	{
		// "WriteTo " and the path: 511 characters, then 600.
		const FString LongestPath = FString::ChrN(511 - 8, TEXT('a'));
		const FString TooLongPath = FString::ChrN(600, TEXT('b'));
		Client.SendWriteTo(*LongestPath);
		Client.SendWriteTo(*TooLongPath);
		Client.SendStop();
		TestTrue(TEXT("The client is still connected after the sends"), Client.IsConnected());

		// Read until the Stop line has come, or for 5 s.
		const FString Expected = TEXT("WriteTo ") + LongestPath + TEXT("\nStop\n");
		TArray<uint8> Received;
		const double StartTime = FPlatformTime::Seconds();
		while (FPlatformTime::Seconds() - StartTime < 5.0 && Received.Num() < 4 * Expected.Len())
		{
			if (Received.Num() >= 5 && FMemory::Memcmp(Received.GetData() + Received.Num() - 5, "Stop\n", 5) == 0)
			{
				break;
			}
			if (Connection->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(100)))
			{
				uint8 Data[1024];
				int32 BytesRead = 0;
				if (!Connection->Recv(Data, sizeof(Data), BytesRead) || BytesRead <= 0)
				{
					break;
				}
				Received.Append(Data, BytesRead);
			}
		}

		const FString ReceivedText = FString::ConstructFromPtrSize(reinterpret_cast<const ANSICHAR*>(Received.GetData()), Received.Num());
		TestEqual(TEXT("Bytes received"), Received.Num(), Expected.Len());
		TestTrue(TEXT("The 511-character command is sent whole, the 600-character one not at all"), ReceivedText == Expected);

		Connection->Close();
		SocketSubsystem->DestroySocket(Connection);
	}

	Client.Disconnect();
	Listener->Close();
	SocketSubsystem->DestroySocket(Listener);
	return true;
}

} // namespace UE::Trace::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
