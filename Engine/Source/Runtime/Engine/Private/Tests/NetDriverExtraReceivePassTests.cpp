// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// UNetDriver::TickDispatchOutsideWorldTick runs an extra receive pass between two world ticks. It must receive the packets
// that arrive after the world's dispatch, and continue the frame of that dispatch instead of starting a new frame.

#include "Misc/AutomationTest.h"
#include "Engine/NetConnection.h"
#include "Engine/GameInstance.h"
#include "Engine/NetDriver.h"
#include "GameMapsSettings.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Net/NetworkMetricsDatabase.h"
#include "Net/NetworkMetricsDefs.h"
#include "Tests/NetTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

/**
 * The test worlds boot the whole project, whose game features, online services and UI log errors and fail ensures that
 * no test world provides for. Automation fails a test on any of them, so this test is judged by its assertions only.
 */
class FNetDriverExtraReceivePassTestBase : public FAutomationTestBase
{
public:
	using FAutomationTestBase::FAutomationTestBase;

	virtual bool SuppressLogs() override
	{
		return true;
	}
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FNetDriverExtraReceivePassTest, FNetDriverExtraReceivePassTestBase, "System.Engine.Networking.ExtraReceivePass.Receives packets between world ticks and continues the frame", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNetDriverExtraReceivePassTest::RunTest(const FString& Parameters)
{
	using namespace UE::Net;

	FNetTestEnsureScope EnsureScope;
	FScopedTestSettings TestSettings;
	// A project can hard-cast to its own GameInstance class, so the worlds use it instead of the engine default
	FTestWorldEngineParams EngineParams;
	EngineParams.GameInstanceClass = GetDefault<UGameMapsSettings>()->GameInstanceClass.TryLoadClass<UGameInstance>();
	FTestWorlds TestWorlds{ EngineParams };
	TestWorlds.SetDescription(GetTestFullName());
	if (!TestTrue(TEXT("Client connected"), TestWorlds.CreateAndConnectClient()))
	{
		return false;
	}

	UNetDriver* ServerDriver = TestWorlds.Server.GetNetDriver();
	UNetDriver* ClientDriver = TestWorlds.Clients.Num() > 0 ? TestWorlds.Clients[0].GetNetDriver() : nullptr;
	TestTrue(TEXT("Server has one client connection"), ServerDriver && ServerDriver->ClientConnections.Num() == 1);
	TestTrue(TEXT("Client has a server connection"), ClientDriver && ClientDriver->ServerConnection);
	// The static analyzer can't see that a failed TestTrue returns false, so the null checks are explicit
	if (!ServerDriver || ServerDriver->ClientConnections.Num() != 1 || !ClientDriver || !ClientDriver->ServerConnection)
	{
		return false;
	}
	UNetConnection* ServerToClient = ServerDriver->ClientConnections[0];

	// The client sends a packet every frame
	ClientDriver->KeepAliveTime = 0.0f;
	TestWorlds.TickAll(5);

	// The server's world tick dispatches, then the client sends packets that the server has not read
	TestWorlds.TickServer();
	TestWorlds.TickClients();

	// Read through lambdas: the values change inside the pass, which the static analyzer can't see
	auto Received = [ServerToClient]() { return ServerToClient->InTotalPackets; };
	auto DispatchTime = [ServerDriver]() { return ServerDriver->LastTickDispatchRealtime; };
	const int32 ReceivedBefore = Received();
	const double DispatchTimeBefore = DispatchTime();

	ServerDriver->TickDispatchOutsideWorldTick();

	TestTrue(FString::Printf(TEXT("The extra pass receives the client's packets (%d before, %d after)"), ReceivedBefore, Received()),
		Received() > ReceivedBefore);
	TestEqual(TEXT("The extra pass keeps the frame's dispatch time, so a hitch before it stays detected"), DispatchTime(), DispatchTimeBefore);
	TestFalse(TEXT("The in-tick state ends with the pass"), ServerDriver->IsInTick());
	TestFalse(TEXT("The extra pass state ends with the pass"), ServerDriver->IsInExtraReceivePass());

	// The next world ticks receive as before, and the connection stays open
	const int32 ReceivedAfterPass = Received();
	TestWorlds.TickAll(5);
	TestTrue(TEXT("The world's dispatch keeps receiving after an extra pass"), Received() > ReceivedAfterPass);
	TestEqual(TEXT("The connection stays open"), static_cast<int32>(ServerToClient->GetConnectionState()), static_cast<int32>(USOCK_Open));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FNetDriverExtraReceivePassBudgetTest, FNetDriverExtraReceivePassTestBase, "System.Engine.Networking.ExtraReceivePass.Skips the pass after a peer used up its processing time", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNetDriverExtraReceivePassBudgetTest::RunTest(const FString& Parameters)
{
	using namespace UE::Net;

	// The server's per-peer processing time. The one or two packets of a client tick never use it up unaided.
	constexpr int32 PerPeerBudgetMilliseconds = 10;

	FNetTestEnsureScope EnsureScope;
	FScopedTestSettings TestSettings;
	// Declared before the worlds, so that it outlives the receive hook that reads it
	bool bSpendBudget = false;
	// A project can hard-cast to its own GameInstance class, so the worlds use it instead of the engine default
	FTestWorldEngineParams EngineParams;
	EngineParams.GameInstanceClass = GetDefault<UGameMapsSettings>()->GameInstanceClass.TryLoadClass<UGameInstance>();
	FTestWorlds TestWorlds{ EngineParams };
	TestWorlds.SetDescription(GetTestFullName());
	if (!TestTrue(TEXT("Client connected"), TestWorlds.CreateAndConnectClient()))
	{
		return false;
	}

	UNetDriver* ServerDriver = TestWorlds.Server.GetNetDriver();
	UNetDriver* ClientDriver = TestWorlds.Clients.Num() > 0 ? TestWorlds.Clients[0].GetNetDriver() : nullptr;
	TestTrue(TEXT("Server has one client connection"), ServerDriver && ServerDriver->ClientConnections.Num() == 1);
	TestTrue(TEXT("Client has a server connection"), ClientDriver && ClientDriver->ServerConnection);
	// The static analyzer can't see that a failed TestTrue returns false, so the null checks are explicit
	if (!ServerDriver || ServerDriver->ClientConnections.Num() != 1 || !ClientDriver || !ClientDriver->ServerConnection)
	{
		return false;
	}
	if (!TestFalse(TEXT("DDoS detection is off, so its gate does not skip the extra pass"), ServerDriver->DDoS.IsDDoSDetectionEnabled()))
	{
		return false;
	}
	UNetConnection* ServerToClient = ServerDriver->ClientConnections[0];

	// The client sends a packet every frame
	ClientDriver->KeepAliveTime = 0.0f;
	TestWorlds.TickAll(5);

	// The deadline turns on after the connect, so that only this test's packets can use up the processing time
	FScopedCVarOverrideInt PerPeerBudget(TEXT("net.IpNetDriverMaxPerPeerProcessingTimeMilliseconds"), PerPeerBudgetMilliseconds);
	FScopedCVarOverrideInt DeadlineOnServer(TEXT("net.IpNetDriverEnableProcessingDeadlineOnServer"), 1);

	// The deadline times ReceivedRawPacket, which runs this hook first, so the armed hook makes one packet cost twice the budget
	ServerToClient->ReceivedRawPacketDel.BindLambda([&bSpendBudget](void* /*Data*/, int32 /*Count*/, bool& /*bBlockReceive*/)
	{
		if (bSpendBudget)
		{
			bSpendBudget = false;
			const double SpendEndSeconds = FPlatformTime::Seconds() + 2.0 * PerPeerBudgetMilliseconds / 1000.0;
			while (FPlatformTime::Seconds() < SpendEndSeconds)
			{
				FPlatformProcess::SleepNoStats(0.001f);
			}
		}
	});

	// Read through lambdas: the values change inside the ticks and the pass, which the static analyzer can't see
	auto Received = [ServerToClient]() { return ServerToClient->InTotalPackets; };
	auto Dropped = [ServerDriver]() { return ServerDriver->GetMetrics()->GetInt(Metric::InPacketsDroppedDueToProcessingDeadline); };

	// The server reads the warm-up's last packets, then the client sends two ticks of packets for world dispatch N
	TestWorlds.TickServer();
	TestWorlds.TickClients();
	TestWorlds.TickClients();

	// World dispatch N: the client's first packet uses up its processing time, so the server drops the client's other packets
	const int64 DroppedBeforeDispatchN = Dropped();
	bSpendBudget = true;
	TestWorlds.TickServer();
	bSpendBudget = false;
	const int64 DroppedInDispatchN = Dropped() - DroppedBeforeDispatchN;
	if (!TestTrue(*FString::Printf(TEXT("World dispatch N drops the client's packets after its processing time ran out, so the deadline is on (%lld dropped)"), DroppedInDispatchN), DroppedInDispatchN > 0))
	{
		return false;
	}

	// The client sends packets after world dispatch N. An extra pass would continue dispatch N, in which the client has no processing time left.
	TestWorlds.TickClients();
	const int32 ReceivedBeforeExtraPass = Received();
	const int64 DroppedBeforeExtraPass = Dropped();
	ServerDriver->TickDispatchOutsideWorldTick();

	// InTotalPackets counts the dropped packets too
	TestEqual(TEXT("The extra pass reads no packets after a peer used up its processing time"), Received(), ReceivedBeforeExtraPass);
	TestEqual(TEXT("The extra pass drops no packets after a peer used up its processing time"), Dropped(), DroppedBeforeExtraPass);

	// World dispatch N+1 starts each peer's processing time again, so it reads the packets that stayed in the socket
	TestWorlds.TickServer();
	TestTrue(FString::Printf(TEXT("World dispatch N+1 reads the packets that the extra pass left in the socket (%d before, %d after)"), ReceivedBeforeExtraPass, Received()),
		Received() > ReceivedBeforeExtraPass);
	TestEqual(TEXT("World dispatch N+1 drops none of them"), Dropped(), DroppedBeforeExtraPass);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
