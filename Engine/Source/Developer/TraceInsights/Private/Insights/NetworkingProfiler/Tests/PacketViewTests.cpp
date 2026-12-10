// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Insights/InsightsManager.h"
#include "Insights/NetworkingProfiler/Tests/NetworkingInsightsTestNames.h"
#include "Insights/NetworkingProfiler/Widgets/SNetworkingProfilerWindow.h"
#include "Insights/NetworkingProfiler/Widgets/SPacketView.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace UE::Insights::NetworkingProfiler
{

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPacketMultiConnectionTest, UE::Insights::Automation::TestNames::GetNetworkingInsightsManualTestName() + TEXT("PacketMultiConnection"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FPacketMultiConnectionTest::RunTest(const FString& Parameters)
{
	const TSharedPtr<FInsightsManager> InsightsManager = FInsightsManager::Get();
	const TSharedPtr<const TraceServices::IAnalysisSession> Session = InsightsManager ? InsightsManager->GetSession() : nullptr;
	if (!Session)
	{
		AddWarning(TEXT("Skipped: open a network trace to check multi-connection selection and packet lanes."));
		return true;
	}

	const TSharedRef<SNetworkingProfilerWindow> Window = MakeShared<SNetworkingProfilerWindow>();
	const TSharedRef<SPacketView> Packets = SNew(SPacketView, Window);
	Window->PacketView = Packets;
	// The window destructor checks that the Packet View was released.
	ON_SCOPE_EXIT { Window->PacketView.Reset(); };
	Window->UpdateAvailableGameInstances();

	TSharedPtr<SNetworkingProfilerWindow::FGameInstanceItem> SelectedGame;
	uint32 MostConnections = 0;
	{
		TraceServices::FAnalysisSessionReadScope ReadScope(*Session);
		const TraceServices::INetProfilerProvider* Provider = TraceServices::ReadNetProfilerProvider(*Session);
		if (!Provider)
		{
			AddWarning(TEXT("Skipped: the trace has no networking provider."));
			return true;
		}
		for (const TSharedPtr<SNetworkingProfilerWindow::FGameInstanceItem>& Game : Window->AvailableGameInstances)
		{
			const uint32 Count = Provider->GetConnectionCount(Game->GetIndex());
			if (Count > MostConnections)
			{
				MostConnections = Count;
				SelectedGame = Game;
			}
		}
	}
	if (MostConnections < 2)
	{
		AddWarning(TEXT("Skipped: the trace needs a game instance with at least two connections."));
		return true;
	}

	Window->GameInstance_OnSelectionChanged(SelectedGame, ESelectInfo::Direct);
	TestEqual(TEXT("Opening a trace selects one connection"), Window->SelectedConnectionIndices.Num(), 1);
	TestEqual(TEXT("One selected connection keeps the single-connection packet view"), Packets->PacketConnections.Num(), 1);

	Window->Connection_OnCheckStateChanged(ECheckBoxState::Checked, Window->AvailableConnections[0]);
	TestEqual(TEXT("Select All includes every available connection"), Window->SelectedConnectionIndices.Num(), int32(MostConnections));
	TestEqual(TEXT("The packet view shows every selected connection"), Packets->PacketConnections.Num(), int32(MostConnections));

	int32 ConnectionsWithPackets = 0;
	{
		TraceServices::FAnalysisSessionReadScope ReadScope(*Session);
		const TraceServices::INetProfilerProvider* Provider = TraceServices::ReadNetProfilerProvider(*Session);
		for (const uint32 ConnectionIndex : Window->SelectedConnectionIndices)
		{
			ConnectionsWithPackets += Provider->GetPacketCount(ConnectionIndex, Window->GetSelectedConnectionMode()) > 0 ? 1 : 0;
		}
	}
	if (ConnectionsWithPackets > 0)
	{
		TestTrue(TEXT("Multiple connections use the frame axis"), Packets->IsFrameAxis());

		int32 PacketsInFirstColumn = 0;
		{
			TraceServices::FAnalysisSessionReadScope ReadScope(*Session);
			const TraceServices::INetProfilerProvider* Provider = TraceServices::ReadNetProfilerProvider(*Session);
			TOptional<uint32> FirstColumnFrameIndex;
			for (const TraceServices::FNetProfilerPacketRange& Range : Packets->GetPacketRanges(0, 1))
			{
				PacketsInFirstColumn += static_cast<int32>(Range.PacketEndIndex - Range.PacketStartIndex + 1);
				Provider->EnumeratePackets(Range.ConnectionIndex, Window->GetSelectedConnectionMode(), Range.PacketStartIndex, Range.PacketEndIndex,
					[this, &FirstColumnFrameIndex]
					(const TraceServices::FNetProfilerPacket& Packet)
					{
						if (!FirstColumnFrameIndex.IsSet())
						{
							FirstColumnFrameIndex = Packet.NetProfilerFrameIndex;
						}
						TestEqual(TEXT("A column holds packets from one frame on every connection"), Packet.NetProfilerFrameIndex, FirstColumnFrameIndex.GetValue());
					});
			}
		}
		TestTrue(TEXT("The first column has packets"), PacketsInFirstColumn > 0);

		const FNetworkPacketSampleRef Sample = Packets->GetSample(0);
		if (TestTrue(TEXT("The first column has a sample"), Sample.IsValid()))
		{
			TestEqual(TEXT("A column aggregates every packet sent in its frame"), Sample.Sample->NumPackets, PacketsInFirstColumn);
		}
		Window->SetSelectedPacket(0, 1);
		TestEqual(TEXT("Selecting a column shows one lane per packet in its frame"), Window->PacketLanes.Num(), PacketsInFirstColumn);
	}

	Window->Connection_OnCheckStateChanged(ECheckBoxState::Unchecked, Window->AvailableConnections[0]);
	TestEqual(TEXT("Clearing All falls back to one connection"), Window->SelectedConnectionIndices.Num(), 1);
	TestEqual(TEXT("One connection restores the single-connection packet view"), Packets->PacketConnections.Num(), 1);
	return true;
}

} // namespace UE::Insights::NetworkingProfiler

#endif
