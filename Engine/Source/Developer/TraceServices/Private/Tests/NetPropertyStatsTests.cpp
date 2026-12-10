// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnalysisServicePrivate.h"
#include "Misc/AutomationTest.h"
#include "Model/NetProfilerProvider.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Insights::Automation
{
FString GetTraceServicesUnitTestBaseName();
}

namespace TraceServices
{

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetPropertyStatsTest, UE::Insights::Automation::GetTraceServicesUnitTestBaseName() + TEXT("NetProfiler.PropertyStats"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FNetPropertyStatsTest::RunTest(const FString& Parameters)
{
	FAnalysisSession Session(0, TEXT("PropertyWaste"), TUniquePtr<UE::Trace::IInDataStream>());
	TUniquePtr<FNetProfilerProvider> OwnedProvider;
	{
		FAnalysisSessionEditScope EditScope(Session);
		OwnedProvider = MakeUnique<FNetProfilerProvider>(Session);
	}
	FNetProfilerProvider& Provider = *OwnedProvider;
	TArray<uint32> Connections;
	{
		FAnalysisSessionEditScope EditScope(Session);
		for (uint32 GameIndex = 0; GameIndex < 2; ++GameIndex)
		{
			FNetProfilerGameInstanceInternal& Game = Provider.CreateGameInstance();
			for (uint64 FrameIndex = 10; FrameIndex <= 12; ++FrameIndex)
			{
				FNetProfilerFrame& Frame = Game.Frames->EmplaceBack();
				Frame.EngineFrameNumber = FrameIndex;
			}
			for (uint32 ConnectionNumber = 0; ConnectionNumber < 2; ++ConnectionNumber)
			{
				const uint32 ConnectionIndex = Provider.CreateConnection(GameIndex).Connection.ConnectionIndex;
				Connections.Add(ConnectionIndex);
				FNetProfilerConnectionData& Data = Provider.EditConnectionData(ConnectionIndex, ENetProfilerConnectionMode::Outgoing);
				for (uint32 FrameIndex = 0; FrameIndex < 3; ++FrameIndex)
				{
					FNetProfilerPacket& Packet = Data.Packets.EmplaceBack();
					Packet.NetProfilerFrameIndex = FrameIndex;
				}
			}
			for (uint64 FrameIndex = 9; FrameIndex <= 13; ++FrameIndex)
			{
				FNetProfilerPropertyStatsSample Sample;
				Sample.EngineFrameNumber = FrameIndex;
				Sample.TypeNameIndex = 1;
				Sample.StateNameIndex = 2;
				Sample.PropertyNameIndex = 3;
				Sample.PollCount = MAX_uint32;
				Provider.AddPropertyStatsSample(GameIndex, Sample);
				Sample.TypeNameIndex = 4;
				Provider.AddPropertyStatsSample(GameIndex, Sample);
				Sample.TypeNameIndex = 1;
				Sample.StateNameIndex = 5;
				Provider.AddPropertyStatsSample(GameIndex, Sample);
				Sample.PropertyNameIndex = 6;
				Provider.AddPropertyStatsSample(GameIndex, Sample);
			}
		}
	}

	FAnalysisSessionReadScope ReadScope(Session);
	auto ReadRows = [&Provider](TConstArrayView<FNetProfilerPacketRange> InRanges, FNetProfilerNameIndexType TypeNameIndex)
	{
		TArray<FNetProfilerAggregatedPropertyStats> Result;
		TUniquePtr<ITable<FNetProfilerAggregatedPropertyStats>> Table(Provider.CreatePropertyStatsAggregation(InRanges, ENetProfilerConnectionMode::Outgoing, TypeNameIndex));
		TUniquePtr<ITableReader<FNetProfilerAggregatedPropertyStats>> Reader(Table->CreateReader());
		for (; Reader->IsValid(); Reader->NextRow())
		{
			Result.Add(*Reader->GetCurrentRow());
		}
		return Result;
	};
	TArray<FNetProfilerPacketRange> Ranges = { { Connections[0], 0, 1 }, { Connections[1], 1, 2 } };
	TArray<FNetProfilerAggregatedPropertyStats> Rows = ReadRows(Ranges, 1);
	TestEqual(TEXT("Distinct states and properties remain separate"), Rows.Num(), 3);
	for (const FNetProfilerAggregatedPropertyStats& Row : Rows)
	{
		TestEqual(TEXT("Overlapping connections count each frame once with 64-bit totals"), Row.PollCount, uint64(MAX_uint32) * 3);
	}
	Ranges = { { Connections[0], 0, 0 }, { Connections[1], 2, 2 } };
	Rows = ReadRows(Ranges, 1);
	TestEqual(TEXT("Disjoint ranges preserve properties"), Rows.Num(), 3);
	for (const FNetProfilerAggregatedPropertyStats& Row : Rows)
	{
		TestEqual(TEXT("Frames in the gap are excluded"), Row.PollCount, uint64(MAX_uint32) * 2);
	}
	Ranges.Add({ Connections[2], 0, 0 });
	Rows = ReadRows(Ranges, 1);
	for (const FNetProfilerAggregatedPropertyStats& Row : Rows)
	{
		TestEqual(TEXT("A different game instance contributes independently"), Row.PollCount, uint64(MAX_uint32) * 3);
	}
	Rows = ReadRows(Ranges, 4);
	TestEqual(TEXT("Type category filter"), Rows.Num(), 1);
	TestTrue(TEXT("Absent category has no synthetic data"), ReadRows(Ranges, 99).IsEmpty());
	Ranges = { { MAX_uint32, 0, 0 }, { Connections[0], 3, 4 }, { Connections[1], 2, 1 } };
	TestTrue(TEXT("Invalid ranges are ignored"), ReadRows(Ranges, 1).IsEmpty());
	Ranges.Reset();
	TestTrue(TEXT("Empty selection is empty"), ReadRows(Ranges, 1).IsEmpty());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetFrameStatsRangeOrderTest, UE::Insights::Automation::GetTraceServicesUnitTestBaseName() + TEXT("NetProfiler.FrameStatsRangeOrder"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FNetFrameStatsRangeOrderTest::RunTest(const FString& Parameters)
{
	FAnalysisSession Session(0, TEXT("FrameStatsRangeOrder"), TUniquePtr<UE::Trace::IInDataStream>());
	TUniquePtr<FNetProfilerProvider> OwnedProvider;
	{
		FAnalysisSessionEditScope EditScope(Session);
		OwnedProvider = MakeUnique<FNetProfilerProvider>(Session);
	}
	FNetProfilerProvider& Provider = *OwnedProvider;
	constexpr uint32 FrameStatsValue = 5;
	uint32 FewPacketsConnection = 0;
	uint32 ManyPacketsConnection = 0;
	{
		FAnalysisSessionEditScope EditScope(Session);
		FNetProfilerGameInstanceInternal& Game = Provider.CreateGameInstance();
		FNetProfilerFrame& Frame = Game.Frames->EmplaceBack();
		Frame.StartStatsIndex = 0;
		Frame.StatsCount = 1;
		Game.FrameStats->EmplaceBack(FNetProfilerStats{ 0, FrameStatsValue });

		auto AddConnection = [&Provider, &Game](uint32 PacketCount)
		{
			const uint32 ConnectionIndex = Provider.CreateConnection(Game.Instance.GameInstanceIndex).Connection.ConnectionIndex;
			FNetProfilerConnectionData& Data = Provider.EditConnectionData(ConnectionIndex, ENetProfilerConnectionMode::Outgoing);
			for (uint32 PacketIndex = 0; PacketIndex < PacketCount; ++PacketIndex)
			{
				Data.Packets.EmplaceBack().NetProfilerFrameIndex = 0;
			}
			return ConnectionIndex;
		};
		FewPacketsConnection = AddConnection(1);
		ManyPacketsConnection = AddConnection(3);
	}

	FAnalysisSessionReadScope ReadScope(Session);
	auto GetFrameStatsSum = [&Provider](TConstArrayView<FNetProfilerPacketRange> Ranges)
	{
		uint64 Sum = 0;
		TUniquePtr<ITable<FNetProfilerAggregatedStatsCounterStats>> Table(Provider.CreateStatsCountersAggregation(Ranges, ENetProfilerConnectionMode::Outgoing));
		TUniquePtr<ITableReader<FNetProfilerAggregatedStatsCounterStats>> Reader(Table->CreateReader());
		for (; Reader->IsValid(); Reader->NextRow())
		{
			Sum += Reader->GetCurrentRow()->Sum;
		}
		return Sum;
	};

	const TArray<FNetProfilerPacketRange> SingleConnection = { { ManyPacketsConnection, 0, 2 } };
	const TArray<FNetProfilerPacketRange> FewFirst = { { FewPacketsConnection, 0, 0 }, { ManyPacketsConnection, 0, 2 } };
	const TArray<FNetProfilerPacketRange> ManyFirst = { { ManyPacketsConnection, 0, 2 }, { FewPacketsConnection, 0, 0 } };
	TestEqual(TEXT("One connection adds frame stats once per packet"), GetFrameStatsSum(SingleConnection), uint64(FrameStatsValue) * 3);
	TestEqual(TEXT("Range order does not change frame stats"), GetFrameStatsSum(FewFirst), GetFrameStatsSum(ManyFirst));
	TestEqual(TEXT("Multiple connections use the largest packet count in the frame"), GetFrameStatsSum(FewFirst), uint64(FrameStatsValue) * 3);
	return !HasAnyErrors();
}

} // namespace TraceServices

#endif
