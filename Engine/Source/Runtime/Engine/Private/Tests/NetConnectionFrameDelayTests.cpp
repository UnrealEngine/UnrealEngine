// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Frame-based packet delay emulation (PktFrameDelay / PktIncomingFrameDelay) must hold every packet for the same number
// of frames. When a packet is sent every frame, the number of packets held back must stay flat; it grows without bound
// if only the oldest held packet counts down each frame.

#include "Misc/AutomationTest.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Tests/NetTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && DO_ENABLE_NET_TEST

namespace UE::Net::Private::FrameDelayTests
{
	constexpr uint32 DelayFrames = 3;
	constexpr int32 WarmUpTicks = 20;
	constexpr int32 MeasuredTicks = 40;
	/** The held-back count may differ by a packet depending on where a send lands in the frame. */
	constexpr int32 AllowedBacklogGrowth = 1;

	struct FConnections
	{
		UNetConnection* ServerToClient = nullptr;
		UNetConnection* ClientToServer = nullptr;
	};

	static bool FindConnections(FAutomationTestBase& Test, FTestWorlds& TestWorlds, FConnections& Out)
	{
		UNetDriver* ServerDriver = TestWorlds.Server.GetNetDriver();
		UNetDriver* ClientDriver = TestWorlds.Clients.Num() > 0 ? TestWorlds.Clients[0].GetNetDriver() : nullptr;
		if (ServerDriver == nullptr || ServerDriver->ClientConnections.Num() != 1)
		{
			Test.AddError(TEXT("Server has one client connection"));
			return false;
		}
		if (ClientDriver == nullptr || ClientDriver->ServerConnection == nullptr)
		{
			Test.AddError(TEXT("Client has a server connection"));
			return false;
		}

		// Send a packet every frame so the delay queue gains one packet per frame.
		ServerDriver->KeepAliveTime = 0.0f;
		ClientDriver->KeepAliveTime = 0.0f;

		Out.ServerToClient = ServerDriver->ClientConnections[0];
		Out.ClientToServer = ClientDriver->ServerConnection;
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetConnectionOutgoingFrameDelayTest, "System.Engine.Networking.PacketEmulation.FrameDelay.Outgoing delay stays fixed when sending every frame", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNetConnectionOutgoingFrameDelayTest::RunTest(const FString& Parameters)
{
	using namespace UE::Net;
	using namespace UE::Net::Private::FrameDelayTests;

	FScopedTestSettings TestSettings;
	FTestWorlds TestWorlds;
	TestWorlds.SetDescription(GetTestFullName());
	if (!TestTrue(TEXT("Client connected"), TestWorlds.CreateAndConnectClient()))
	{
		return false;
	}

	FConnections Connections;
	if (!FindConnections(*this, TestWorlds, Connections))
	{
		return false;
	}

	// Read through lambdas: the counters change inside the tick calls, which the static analyzer can't see.
	auto Sent = [&Connections]() { return Connections.ServerToClient->OutTotalPackets; };
	// Packets the server sent that the client has not received yet.
	auto HeldBack = [&Connections]() { return Connections.ServerToClient->OutTotalPackets - Connections.ClientToServer->InTotalPackets; };

	auto TickDelayingServer = [&TestWorlds](int32 NumTicks)
	{
		for (int32 Tick = 0; Tick < NumTicks; ++Tick)
		{
			TestWorlds.TickServerAndDelay(DelayFrames);
			TestWorlds.TickClients();
		}
	};

	TickDelayingServer(WarmUpTicks);
	const int32 HeldBackAfterWarmUp = HeldBack();
	const int32 SentBefore = Sent();

	TickDelayingServer(MeasuredTicks);
	const int32 HeldBackAtEnd = HeldBack();
	const int32 SentDuring = Sent() - SentBefore;

	TestTrue(FString::Printf(TEXT("Server sends at least one packet per frame (%d in %d frames)"), SentDuring, MeasuredTicks),
		SentDuring >= MeasuredTicks);
	TestTrue(FString::Printf(TEXT("Packets held back stay flat (%d after warm-up, %d after %d more frames)"), HeldBackAfterWarmUp, HeldBackAtEnd, MeasuredTicks),
		HeldBackAtEnd <= HeldBackAfterWarmUp + AllowedBacklogGrowth);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetConnectionIncomingFrameDelayTest, "System.Engine.Networking.PacketEmulation.FrameDelay.Incoming delay stays fixed when receiving every frame", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNetConnectionIncomingFrameDelayTest::RunTest(const FString& Parameters)
{
	using namespace UE::Net;
	using namespace UE::Net::Private::FrameDelayTests;

	FScopedTestSettings TestSettings;
	FTestWorlds TestWorlds;
	TestWorlds.SetDescription(GetTestFullName());
	if (!TestTrue(TEXT("Client connected"), TestWorlds.CreateAndConnectClient()))
	{
		return false;
	}

	FConnections Connections;
	if (!FindConnections(*this, TestWorlds, Connections))
	{
		return false;
	}

	UNetDriver* ClientDriver = TestWorlds.Clients[0].GetNetDriver();
	ClientDriver->PacketSimulationSettings.PktIncomingFrameDelay = DelayFrames;
	ClientDriver->OnPacketSimulationSettingsChanged();

	// Read through lambdas: the counters change inside the tick calls, which the static analyzer can't see.
	auto Received = [&Connections]() { return Connections.ClientToServer->InTotalPackets; };
	// Packets the client received that it has not processed yet.
	auto HeldBack = [&Connections]() { return Connections.ClientToServer->InTotalPackets - Connections.ClientToServer->InPacketId; };

	TestWorlds.TickAll(WarmUpTicks);
	const int32 HeldBackAfterWarmUp = HeldBack();
	const int32 ReceivedBefore = Received();

	TestWorlds.TickAll(MeasuredTicks);
	const int32 HeldBackAtEnd = HeldBack();
	const int32 ReceivedDuring = Received() - ReceivedBefore;

	ClientDriver->PacketSimulationSettings.PktIncomingFrameDelay = 0;
	ClientDriver->OnPacketSimulationSettingsChanged();

	TestTrue(FString::Printf(TEXT("Client receives at least one packet per frame (%d in %d frames)"), ReceivedDuring, MeasuredTicks),
		ReceivedDuring >= MeasuredTicks);
	TestTrue(FString::Printf(TEXT("Packets held back stay flat (%d after warm-up, %d after %d more frames)"), HeldBackAfterWarmUp, HeldBackAtEnd, MeasuredTicks),
		HeldBackAtEnd <= HeldBackAfterWarmUp + AllowedBacklogGrowth);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && DO_ENABLE_NET_TEST
