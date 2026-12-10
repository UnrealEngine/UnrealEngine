// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Insights/NetworkingProfiler/ViewModels/NetReplicationHotspots.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Insights/InsightsManager.h"
#include "Insights/NetworkingProfiler/Tests/NetworkingInsightsTestNames.h"
#include "Misc/AutomationTest.h"

namespace UE::Insights::NetworkingProfiler
{

static FNetReplicationEvent MakeEvent(const TCHAR* Name, uint32 Level, uint32 Start, uint32 End, uint32 Object = 0)
{
	FNetReplicationEvent Event;
	Event.Name = Name;
	Event.ObjectName = Object ? Name : TEXT("");
	Event.Content.ObjectInstanceIndex = Object;
	Event.Content.Level = Level;
	Event.Content.StartPos = Start;
	Event.Content.EndPos = End;
	return Event;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetReplicationHotspotsTest, UE::Insights::Automation::TestNames::GetNetworkingInsightsUnitTestName() + TEXT("ReplicationMembers.Aggregation"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FNetReplicationHotspotsTest::RunTest(const FString& Parameters)
{
	const auto FindRow = [](const TArray<FNetReplicationHotspotPtr>& Rows, const TCHAR* Name) -> FNetReplicationHotspotPtr
	{
		const FNetReplicationHotspotPtr* Found = Rows.FindByPredicate([Name](const FNetReplicationHotspotPtr& Row) { return Row->Name == Name; });
		return Found ? *Found : nullptr;
	};

	FNetReplicationStats Aggregation;
	TArray<FNetReplicationEvent> Events = {
		MakeEvent(TEXT("Player"), 0, 0, 300, 1),
		MakeEvent(TEXT("RPCs"), 1, 0, 200), MakeEvent(TEXT("Ordered"), 2, 0, 200), MakeEvent(TEXT("Reliable"), 3, 0, 200),
		MakeEvent(TEXT("HugeObjectState"), 4, 0, 200), MakeEvent(TEXT("PartialNetBlob"), 5, 0, 200),
		MakeEvent(TEXT("Seq 1007 First part of 9"), 6, 0, 200), MakeEvent(TEXT("Payload"), 7, 0, 200),
		MakeEvent(TEXT("HugeObjectState"), 8, 0, 200), MakeEvent(TEXT("Player"), 9, 0, 200, 1),
		MakeEvent(TEXT("Player_State"), 10, 0, 100), MakeEvent(TEXT("Health"), 11, 0, 80), MakeEvent(TEXT("FIntNetSerializer"), 12, 0, 80),
		MakeEvent(TEXT("Shield"), 11, 80, 100),
		MakeEvent(TEXT("SendMove"), 1, 200, 300), MakeEvent(TEXT("RPCSize"), 2, 200, 208),
		MakeEvent(TEXT("FunctionLocator"), 2, 208, 216), MakeEvent(TEXT("FunctionParams"), 2, 216, 300),
		MakeEvent(TEXT("Position"), 3, 216, 300) };
	Aggregation.AddPacket(1.0, Events);
	Events[6].Name = TEXT("Seq 1028 First part of 10");
	for (FNetReplicationEvent& Event : Events)
	{
		Event.Content.Level += 3;
	}
	Aggregation.AddPacket(2.0, Events);
	Events[10].Name = TEXT("Player_InitOnly");
	Aggregation.AddPacket(3.0, Events);
	FNetReplicationHotspotResult Result = MakeReplicationHotspots(Aggregation);
	TestEqual(TEXT("Property and RPC categories across all destinations and fragments"), Result.Roots.Num(), 2);
	TestEqual(TEXT("Only top-level properties are listed, without transport, serializers, or instance rows"), Result.Properties.Num(), 2);
	const FNetReplicationHotspotPtr Health = FindRow(Result.Properties, TEXT("Health"));
	if (TestTrue(TEXT("Property is visible without expanding any wrapper"), Health.IsValid()))
	{
		TestEqual(TEXT("Each destination contributes property traffic"), Health->Node->GetReplicationStats().TotalInclusive, uint64(240));
		TestEqual(TEXT("Init and normal states combine into the same member"), Health->Node->GetReplicationStats().InstanceCount, uint64(3));
		TestEqual(TEXT("Property row has no nested serializer or NetId dropdowns"), Health->Node->GetChildren().Num(), 0);
		TestEqual(TEXT("Owner is shown separately from the field"), Health->OwnerName, FString(TEXT("Player")));
	}
	TestEqual(TEXT("Property budget includes each payload once"), Result.PropertyBits, uint64(300));
	TestEqual(TEXT("RPC budget includes calls once, without counting parameters separately"), Result.RPCBits, uint64(300));
	TestEqual(TEXT("One named RPC, with no RPC transport rows"), Result.RPCs.Num(), 1);
	if (Result.Roots.Num() == 2 && Result.Roots[0]->Children.Num() == 1 && Result.Roots[1]->Children.Num() == 1)
	{
		TestEqual(TEXT("Type payload is the sum of recognized properties and RPCs"), Result.PropertyBits + Result.RPCBits, uint64(600));
		TestEqual(TEXT("Type property count"), Result.Roots[0]->Children[0]->Stats.InstanceCount, uint64(6));
		TestEqual(TEXT("Type RPC count"), Result.Roots[1]->Children[0]->Stats.InstanceCount, uint64(3));
	}

	FNetReplicationStats Conditionals;
	Events = { MakeEvent(TEXT("Player"), 0, 0, 100, 1), MakeEvent(TEXT("DeltaCompressed"), 1, 0, 100),
		MakeEvent(TEXT("Player_LifetimeConditionals"), 2, 0, 40), MakeEvent(TEXT("OwnerOnly"), 3, 0, 40), MakeEvent(TEXT("Health"), 4, 0, 40),
		MakeEvent(TEXT("PlayerInventory"), 2, 40, 100), MakeEvent(TEXT("Dynamic"), 3, 40, 100), MakeEvent(TEXT("Inventory"), 4, 40, 100),
		MakeEvent(TEXT("FStructNetSerializer"), 5, 40, 100), MakeEvent(TEXT("Items"), 6, 40, 100), MakeEvent(TEXT("FArrayPropertyNetSerializer"), 7, 40, 100), MakeEvent(TEXT("Element"), 8, 40, 100) };
	Conditionals.AddPacket(1.0, Events);
	Result = MakeReplicationHotspots(Conditionals);
	TestEqual(TEXT("Conditions and nested array elements do not become rows"), Result.Properties.Num(), 2);
	TestTrue(TEXT("Conditional property is recognized"), FindRow(Result.Properties, TEXT("Health")).IsValid());
	TestTrue(TEXT("Custom property fragment is recognized"), FindRow(Result.Properties, TEXT("Inventory")).IsValid());
	TestEqual(TEXT("Nested fast array contributes its property size once"), Result.PropertyBits, uint64(100));

	FNetReplicationStats ConditionName;
	Events = { MakeEvent(TEXT("Player"), 0, 0, 100, 1), MakeEvent(TEXT("Player_State"), 1, 0, 100),
		MakeEvent(TEXT("OwnerOnly"), 2, 0, 100), MakeEvent(TEXT("FIntNetSerializer"), 3, 0, 100) };
	ConditionName.AddPacket(1.0, Events);
	Result = MakeReplicationHotspots(ConditionName);
	TestEqual(TEXT("A property sharing a condition name is retained without promoting its serializer"), Result.Properties.Num(), 1);
	TestTrue(TEXT("State context distinguishes a property from a condition wrapper"), FindRow(Result.Properties, TEXT("OwnerOnly")).IsValid());

	FNetReplicationStats Protocols;
	Events = { MakeEvent(TEXT("Player"), 0, 0, 100, 1), MakeEvent(TEXT("Player_State"), 1, 0, 100), MakeEvent(TEXT("Health"), 2, 0, 100) };
	Events[0].TypeId = 123;
	Protocols.AddPacket(1.0, Events);
	Events[0].TypeId = 456;
	Protocols.AddPacket(2.0, Events);
	Result = MakeReplicationHotspots(Protocols);
	TestEqual(TEXT("Different protocol identities stay distinct without displaying IDs as rows"), Result.Roots.IsEmpty() ? 0 : Result.Roots[0]->Children.Num(), 2);

	FNetReplicationStats Samples;
	Events[0].TypeId = 0;
	Samples.AddPacket(1.0, Events);
	for (FNetReplicationEvent& Event : Events)
	{
		Event.Content.EndPos = 200;
	}
	Samples.AddPacket(1.0, Events);
	Result = MakeReplicationHotspots(Samples);
	TestEqual(TEXT("One property across connections"), Result.Properties.Num(), 1);
	TestEqual(TEXT("Single timestamp has no invented rate"), Result.Duration, 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetReplicationPayloadTest, UE::Insights::Automation::TestNames::GetNetworkingInsightsUnitTestName() + TEXT("ReplicationMembers.PayloadAndHeat"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FNetReplicationPayloadTest::RunTest(const FString& Parameters)
{
	FNetReplicationStats Aggregation;
	const TArray<FNetReplicationEvent> Events = {
		MakeEvent(TEXT("Pawn"), 0, 0, 200, 1), MakeEvent(TEXT("Pawn_State"), 1, 0, 120),
		MakeEvent(TEXT("Movement"), 2, 0, 120), MakeEvent(TEXT("FRepMovementNetSerializer"), 3, 0, 120),
		MakeEvent(TEXT("Location"), 4, 0, 80), MakeEvent(TEXT("FVectorNetSerializer"), 5, 0, 80),
		MakeEvent(TEXT("X"), 6, 0, 40), MakeEvent(TEXT("Y"), 6, 40, 70),
		MakeEvent(TEXT("Velocity"), 4, 80, 100), MakeEvent(TEXT("FVectorNetSerializer"), 5, 80, 100),
		MakeEvent(TEXT("Ref_SomeObject_9183"), 6, 80, 100),
		MakeEvent(TEXT("DoAction"), 1, 120, 200), MakeEvent(TEXT("FieldHeader"), 2, 120, 136),
		MakeEvent(TEXT("Value"), 2, 136, 200), MakeEvent(TEXT("LegacyRPC"), 2, 120, 200) };
	Aggregation.AddPacket(1.0, Events);
	Aggregation.AddPacket(2.0, Events);
	FNetReplicationHotspotResult Result = MakeReplicationHotspots(Aggregation);
	TestEqual(TEXT("One property and one legacy RPC"), Result.Properties.Num() + Result.RPCs.Num(), 2);
	TestEqual(TEXT("Overview has property and RPC categories"), Result.Roots.Num(), 2);
	if (TestEqual(TEXT("Property present"), Result.Properties.Num(), 1))
	{
		const FNetReplicationHotspotPtr Property = Result.Properties[0];
		TestEqual(TEXT("Main overview stops at the property"), Property->Children.Num(), 0);
		const FNetReplicationHotspotPtr Payload = MakeReplicationPayloadTree(Property);
		TestEqual(TEXT("Property framing remains in self cost"), Payload->Stats.TotalExclusive, uint64(40));
		if (TestEqual(TEXT("Named fields survive while serializers disappear"), Payload->Children.Num(), 2))
		{
			const FNetReplicationHotspotPtr Location = Payload->Children[0];
			TestEqual(TEXT("Largest field"), Location->Name, FString(TEXT("Location")));
			TestEqual(TEXT("Field framing uses its own eight-percent payload share"), Location->Heat, 0.5f);
			TestTrue(TEXT("Branches containing contributors expand"), Location->bHasPayloadHotspot);
			TestEqual(TEXT("Field self size includes serializer framing"), Location->Stats.TotalExclusive, uint64(20));
			TestEqual(TEXT("Share uses the immediate visible parent"), Location->ParentBits, uint64(240));
			TestEqual(TEXT("Two nested gameplay fields"), Location->Children.Num(), 2);
			TestEqual(TEXT("Object reference metadata is not a payload field"), Payload->Children[1]->Children.Num(), 0);
			TestEqual(TEXT("Hidden reference bytes remain charged"), Payload->Children[1]->Stats.TotalExclusive, uint64(40));
		}
		TestEqual(TEXT("Most expensive member is fully hot"), Property->Heat, 1.0f);
	}
	if (TestEqual(TEXT("Legacy RPC is recognized without a name prefix"), Result.RPCs.Num(), 1))
	{
		const FNetReplicationHotspotPtr RPC = Result.RPCs[0];
		TestEqual(TEXT("RPC marker is not counted as another call"), RPC->Stats.InstanceCount, uint64(2));
		TestEqual(TEXT("RPC framing remains in self bytes"), RPC->Stats.TotalExclusive, uint64(32));
		TestEqual(TEXT("Legacy parameters become payload fields"), RPC->Node->GetChildren().Num(), 1);
		TestTrue(TEXT("Heat is continuous rather than bucketed"), FMath::IsNearlyEqual(RPC->Heat, 2.0f / 3.0f));
	}
	for (const FNetReplicationHotspotPtr& Root : Result.Roots)
	{
		TestEqual(TEXT("Categories stay neutral"), Root->Heat, -1.0f);
		TestEqual(TEXT("Types do not inherit heat"), Root->Children[0]->Heat, -1.0f);
	}
	FNetReplicationStats Contributions;
	const TArray<FNetReplicationEvent> ContributionEvents = {
		MakeEvent(TEXT("QuestComponent"), 0, 0, 100000, 1), MakeEvent(TEXT("QuestComponent_State"), 1, 0, 100000),
		MakeEvent(TEXT("QuestData"), 2, 0, 100000), MakeEvent(TEXT("ObjectiveStates"), 3, 0, 40000),
		MakeEvent(TEXT("ShortDescription"), 4, 0, 6000), MakeEvent(TEXT("DisplayName"), 4, 6000, 12000),
		MakeEvent(TEXT("Description"), 4, 12000, 18000), MakeEvent(TEXT("SmallA"), 4, 18000, 22000),
		MakeEvent(TEXT("SmallB"), 4, 22000, 26000), MakeEvent(TEXT("SmallC"), 4, 26000, 30000),
		MakeEvent(TEXT("SmallD"), 4, 30000, 34000), MakeEvent(TEXT("SmallE"), 4, 34000, 38000),
		MakeEvent(TEXT("SmallF"), 4, 38000, 40000), MakeEvent(TEXT("QuestTemplateId"), 3, 40000, 61000),
		MakeEvent(TEXT("BelowAmber"), 3, 61000, 65999), MakeEvent(TEXT("AmberBoundary"), 3, 65999, 70999),
		MakeEvent(TEXT("BelowRed"), 3, 70999, 80998), MakeEvent(TEXT("RedBoundary"), 3, 80998, 90998),
		MakeEvent(TEXT("Remaining"), 3, 90998, 100000) };
	Contributions.AddPacket(1.0, ContributionEvents);
	Contributions.AddPacket(2.0, ContributionEvents);
	const FNetReplicationHotspotResult ContributionResult = MakeReplicationHotspots(Contributions);
	if (TestEqual(TEXT("Contribution fixture has one property"), ContributionResult.Properties.Num(), 1))
	{
		const FNetReplicationHotspotPtr Member = ContributionResult.Properties[0];
		const FNetReplicationHotspotPtr Payload = MakeReplicationPayloadTree(Member);
		TestEqual(TEXT("Wrapper totals do not double-count child bytes in highlights"), Payload->Heat, 0.0f);
		TestTrue(TEXT("Neutral wrappers expand to expose contributors"), Payload->bHasPayloadHotspot);
		if (TestEqual(TEXT("All contribution branches are retained"), Payload->Children.Num(), 7))
		{
			const FNetReplicationHotspotPtr Objectives = Payload->Children[0];
			TestEqual(TEXT("Largest inclusive branch stays neutral with no exclusive bytes"), Objectives->Heat, 0.0f);
			TestTrue(TEXT("Neutral branch expands for all flagged children"), Objectives->bHasPayloadHotspot);
			if (TestEqual(TEXT("Objective fields are retained"), Objectives->Children.Num(), 9))
			{
				for (int32 Index = 0; Index < 3; ++Index)
				{
					TestEqual(TEXT("Equal text costs are all amber regardless of names or order"), Objectives->Children[Index]->Heat, 0.5f);
				}
				TestEqual(TEXT("Small fields remain neutral"), Objectives->Children[3]->Heat, 0.0f);
			}
			TestEqual(TEXT("Large field outside the largest branch is red"), Payload->Children[1]->Heat, 1.0f);
			TestEqual(TEXT("Below five percent stays neutral despite display rounding"), Payload->Children[2]->Heat, 0.0f);
			TestFalse(TEXT("Small leaf does not request expansion"), Payload->Children[2]->bHasPayloadHotspot);
			TestEqual(TEXT("Five percent is inclusive for amber"), Payload->Children[3]->Heat, 0.5f);
			TestEqual(TEXT("Below ten percent stays amber despite display rounding"), Payload->Children[4]->Heat, 0.5f);
			TestEqual(TEXT("Ten percent is inclusive for red"), Payload->Children[5]->Heat, 1.0f);
		}
		const FNetReplicationHotspotPtr ZeroTotal = MakeShared<FNetReplicationHotspot>(*Member);
		ZeroTotal->Stats.TotalInclusive = 0;
		const FNetReplicationHotspotPtr EmptyPayload = MakeReplicationPayloadTree(ZeroTotal);
		TestEqual(TEXT("Unavailable total has no heat"), EmptyPayload->Heat, 0.0f);
		TestFalse(TEXT("Unavailable total does not flag any descendants"), EmptyPayload->bHasPayloadHotspot);
	}

	FNetReplicationStats Unmarked;
	TArray<FNetReplicationEvent> UnmarkedEvents = { MakeEvent(TEXT("Pawn"), 0, 0, 16, 1), MakeEvent(TEXT("ServerNamedProperty"), 1, 0, 16), MakeEvent(TEXT("FieldHeader"), 2, 0, 16) };
	Unmarked.AddPacket(1.0, UnmarkedEvents);
	TestEqual(TEXT("Unmarked field headers and Server prefixes are not guessed to be RPCs"), MakeReplicationHotspots(Unmarked).RPCs.Num(), 0);
	FNetReplicationStats EmptyRPC;
	UnmarkedEvents.Add(MakeEvent(TEXT("LegacyRPC"), 2, 0, 16));
	EmptyRPC.AddPacket(1.0, UnmarkedEvents);
	TestEqual(TEXT("Header-only RPCs are counted"), MakeReplicationHotspots(EmptyRPC).RPCs.Num(), 1);
	FNetReplicationStats MarkerOnly;
	UnmarkedEvents.RemoveAt(2);
	MarkerOnly.AddPacket(1.0, UnmarkedEvents);
	TestEqual(TEXT("A field named LegacyRPC without a field header is not a call"), MakeReplicationHotspots(MarkerOnly).RPCs.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetReplicationHotspotsTraceTest, UE::Insights::Automation::TestNames::GetNetworkingInsightsManualTestName() + TEXT("ReplicationMembers"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FNetReplicationHotspotsTraceTest::RunTest(const FString& Parameters)
{
	const TSharedPtr<FInsightsManager> Manager = FInsightsManager::Get();
	const TSharedPtr<const TraceServices::IAnalysisSession> Session = Manager ? Manager->GetSession() : nullptr;
	if (!Session)
	{
		AddWarning(TEXT("Skipped: open a network trace to run provider integration checks."));
		return true;
	}
	FThreadSafeBool Cancelled(false);
	FNetReplicationHotspotQuery Query;
	TMap<uint32, TArray<uint32>> GameConnections;
	TMap<uint32, uint64> OutgoingCounts;
	TMap<uint32, uint64> IncomingCounts;
	{
		TraceServices::FAnalysisSessionReadScope ReadScope(*Session);
		const TraceServices::INetProfilerProvider* Provider = TraceServices::ReadNetProfilerProvider(*Session);
		if (Provider)
		{
			Provider->ReadGameInstances(
				[Provider, &GameConnections, &OutgoingCounts, &IncomingCounts]
				(const TraceServices::FNetProfilerGameInstance& Game)
				{
					Provider->ReadConnections(Game.GameInstanceIndex,
						[Provider, &GameConnections, &OutgoingCounts, &IncomingCounts]
						(const TraceServices::FNetProfilerConnection& Connection)
						{
							GameConnections.FindOrAdd(Connection.GameInstanceIndex).Add(Connection.ConnectionIndex);
							OutgoingCounts.FindOrAdd(Connection.GameInstanceIndex) += Provider->GetPacketCount(Connection.ConnectionIndex, TraceServices::ENetProfilerConnectionMode::Outgoing);
							IncomingCounts.FindOrAdd(Connection.GameInstanceIndex) += Provider->GetPacketCount(Connection.ConnectionIndex, TraceServices::ENetProfilerConnectionMode::Incoming);
						});
				});
		}
	}
	TestTrue(TEXT("The trace has connections to exercise selection filtering"), !GameConnections.IsEmpty());
	FNetReplicationHotspotResult Outgoing;
	for (const TPair<uint32, TArray<uint32>>& Game : GameConnections)
	{
		Query.GameInstanceIndex = Game.Key;
		Query.ConnectionIndices = Game.Value;
		for (const TraceServices::ENetProfilerConnectionMode Mode : { TraceServices::ENetProfilerConnectionMode::Outgoing, TraceServices::ENetProfilerConnectionMode::Incoming })
		{
			Query.Mode = Mode;
			FNetReplicationHotspotResult Result = QueryReplicationHotspots(*Session, Query, Cancelled);
			const uint64 ExpectedCount = Mode == TraceServices::ENetProfilerConnectionMode::Outgoing ? OutgoingCounts.FindRef(Game.Key) : IncomingCounts.FindRef(Game.Key);
			TestEqual(TEXT("Only the selected game instance and traffic direction contribute"), Result.PacketCount, ExpectedCount);
			AddInfo(FString::Printf(TEXT("Game %u, direction %d: %llu packets, %d properties, %d RPCs."), Game.Key, int32(Mode), Result.PacketCount, Result.Properties.Num(), Result.RPCs.Num()));
			if (Mode == TraceServices::ENetProfilerConnectionMode::Outgoing && Result.PropertyBits + Result.RPCBits > Outgoing.PropertyBits + Outgoing.RPCBits)
			{
				Outgoing = MoveTemp(Result);
			}
		}
	}
	if (!GameConnections.IsEmpty())
	{
		const TPair<uint32, TArray<uint32>>& Game = *GameConnections.CreateConstIterator();
		Query.GameInstanceIndex = Game.Key;
		Query.ConnectionIndices = { Game.Value[0] };
		Query.Mode = TraceServices::ENetProfilerConnectionMode::Outgoing;
		Query.StartIndex = 0;
		Query.EndIndex = 1;
		const uint64 ExpectedCount = QueryReplicationHotspots(*Session, Query, Cancelled).PacketCount;
		TestTrue(TEXT("Single-connection range uses local packet indices and excludes its end"), ExpectedCount <= 1);
		Cancelled = true;
		TestEqual(TEXT("Cancelled queries do not return stale data"), QueryReplicationHotspots(*Session, Query, Cancelled).PacketCount, uint64(0));
		Cancelled = false;
		Query.GameInstanceIndex = MAX_uint32;
		TestEqual(TEXT("Connections from another game instance are excluded"), QueryReplicationHotspots(*Session, Query, Cancelled).PacketCount, uint64(0));
	}
	Query.ConnectionIndices.Reset();
	TestEqual(TEXT("No connections means no results"), QueryReplicationHotspots(*Session, Query, Cancelled).PacketCount, uint64(0));
	AddInfo(FString::Printf(TEXT("Selected game instance: %llu outgoing packets, %u connections, %d RPCs, %d properties."), Outgoing.PacketCount, Outgoing.ConnectionCount, Outgoing.RPCs.Num(), Outgoing.Properties.Num()));
	TArray<FNetReplicationHotspotPtr> Ranked = Outgoing.Properties;
	Ranked.Sort(
		[](const FNetReplicationHotspotPtr& Left, const FNetReplicationHotspotPtr& Right)
		{
			return Left->Node->GetReplicationStats().TotalInclusive > Right->Node->GetReplicationStats().TotalInclusive;
		});
	for (int32 Index = 0; Index < FMath::Min(10, Ranked.Num()); ++Index)
	{
		const FNetReplicationHotspotPtr& Row = Ranked[Index];
		AddInfo(FString::Printf(TEXT("Property: %s.%s | %.2f B | %llu writes"), *Row->OwnerName, *Row->Name, double(Row->Node->GetReplicationStats().TotalInclusive) / 8.0, Row->Node->GetReplicationStats().InstanceCount));
		if (Index == 0)
		{
			const FNetReplicationHotspotPtr Payload = MakeReplicationPayloadTree(Row);
			for (const FNetReplicationHotspotPtr& Field : Payload->Children)
			{
				AddInfo(FString::Printf(TEXT("Payload field: %s | %.2f exclusive B | contribution heat: %.1f"), *Field->Name, double(Field->Stats.TotalExclusive) / 8.0, Field->Heat));
			}
		}
	}
	return true;
}

} // namespace UE::Insights::NetworkingProfiler
#endif
