// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Insights/NetworkingProfiler/ViewModels/NetReplicationStats.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Insights/NetworkingProfiler/Tests/NetworkingInsightsTestNames.h"
#include "Misc/AutomationTest.h"

namespace UE::Insights::NetworkingProfiler
{

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetReplicationStatsTest, UE::Insights::Automation::TestNames::GetNetworkingInsightsUnitTestName() + TEXT("ReplicationBreakdown"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FNetReplicationStatsTest::RunTest(const FString& Parameters)
{
	const auto MakeEvent = [](const TCHAR* Name, uint32 Level, uint32 Start, uint32 End, uint32 ObjectIndex = 0)
	{
		FNetReplicationEvent Event;
		Event.Name = Name;
		Event.Content.Level = Level;
		Event.Content.StartPos = Start;
		Event.Content.EndPos = End;
		Event.Content.EventTypeIndex = Level;
		Event.Content.ObjectInstanceIndex = ObjectIndex;
		Event.ObjectName = ObjectIndex != 0 ? Name : TEXT("");
		return Event;
	};
	const auto FindChild = [](const FNetReplicationNodePtr& Parent, const TCHAR* Name) -> FNetReplicationNodePtr
	{
		if (Parent)
		{
			for (const FBaseTreeNodePtr& Child : Parent->GetChildren())
			{
				if (Child->GetDisplayName().ToString() == Name)
				{
					return StaticCastSharedPtr<FNetReplicationNode>(Child);
				}
			}
		}
		return nullptr;
	};

	FNetReplicationStats Overlap;
	TArray<FNetReplicationEvent> Events = { MakeEvent(TEXT("Player"), 0, 0, 100, 1), MakeEvent(TEXT("Player_State"), 1, 0, 100),
		MakeEvent(TEXT("Payload"), 2, 0, 100), MakeEvent(TEXT("First"), 3, 0, 80), MakeEvent(TEXT("Second"), 3, 40, 120) };
	Overlap.AddPacket(1.0, Events);
	const FNetReplicationNodePtr OverlapPayload = FindChild(FindChild(Overlap.GetObjectTypes(), TEXT("Player")), TEXT("Payload"));
	if (TestTrue(TEXT("Overlapping payload exists"), OverlapPayload.IsValid()))
	{
		TestEqual(TEXT("Overlapping and oversized children cannot underflow exclusive bits"), OverlapPayload->GetReplicationStats().TotalExclusive, uint64(0));
		TestEqual(TEXT("Single timestamp has no rate denominator"), Overlap.GetDuration(), 0.0);
	}

	FNetReplicationStats RPCTarget;
	Events = { MakeEvent(TEXT("SendMove"), 0, 0, 100), MakeEvent(TEXT("RPCSize"), 1, 0, 8),
		MakeEvent(TEXT("TargetObject"), 1, 8, 40), MakeEvent(TEXT("FullNetObjectReference"), 2, 8, 24),
		MakeEvent(TEXT("NetObjectReference"), 3, 8, 24), MakeEvent(TEXT("Player"), 4, 8, 24, 1),
		MakeEvent(TEXT("FullNetObjectReference"), 2, 24, 40), MakeEvent(TEXT("NetObjectReference"), 3, 24, 40),
		MakeEvent(TEXT("MovementComponent"), 4, 24, 40, 2), MakeEvent(TEXT("FunctionLocator"), 1, 40, 48),
		MakeEvent(TEXT("FunctionParams"), 1, 48, 100), MakeEvent(TEXT("Vehicle"), 2, 48, 80, 3), MakeEvent(TEXT("Position"), 2, 80, 100) };
	RPCTarget.AddPacket(1.0, Events);
	const FNetReplicationNodePtr TargetRPC = FindChild(FindChild(RPCTarget.GetRPCs(), TEXT("MovementComponent")), TEXT("SendMove"));
	if (TestTrue(TEXT("RPC target comes from the subobject reference in its header"), TargetRPC.IsValid()))
	{
		TestFalse(TEXT("Parameter object reference is not a payload field"), FindChild(TargetRPC, TEXT("Vehicle")).IsValid());
		TestTrue(TEXT("Named parameter remains under the RPC target"), FindChild(TargetRPC, TEXT("Position")).IsValid());
	}

	FNetReplicationStats Owners;
	Events = { MakeEvent(TEXT("Player"), 0, 0, 100, 1), MakeEvent(TEXT("Player_State"), 1, 0, 100), MakeEvent(TEXT("Health"), 2, 0, 20),
		MakeEvent(TEXT("Vehicle"), 0, 100, 200, 2), MakeEvent(TEXT("Vehicle_State"), 1, 100, 200), MakeEvent(TEXT("Health"), 2, 100, 150) };
	Owners.AddPacket(1.0, Events);
	const FNetReplicationNodePtr PlayerHealth = FindChild(FindChild(Owners.GetObjectTypes(), TEXT("Player")), TEXT("Health"));
	const FNetReplicationNodePtr VehicleHealth = FindChild(FindChild(Owners.GetObjectTypes(), TEXT("Vehicle")), TEXT("Health"));
	if (TestTrue(TEXT("Same property name under different types stays separate"), PlayerHealth && VehicleHealth))
	{
		TestEqual(TEXT("Player property size"), PlayerHealth->GetReplicationStats().TotalInclusive, uint64(20));
		TestEqual(TEXT("Vehicle property size"), VehicleHealth->GetReplicationStats().TotalInclusive, uint64(50));
	}

	FNetReplicationStats Committed;
	Events = { MakeEvent(TEXT("Player"), 0, 0, 100, 1), MakeEvent(TEXT("Player_State"), 1, 0, 100),
		MakeEvent(TEXT("Payload"), 2, 0, 20), MakeEvent(TEXT("Payload"), 2, 0, 500) };
	Events[2].Content.bIsCommitSummary = true;
	Events[3].Content.CommitInjectDepth = 1;
	Committed.AddPacket(1.0, Events);
	const FNetReplicationNodePtr Payload = FindChild(FindChild(Committed.GetObjectTypes(), TEXT("Player")), TEXT("Payload"));
	if (TestTrue(TEXT("Committed payload exists"), Payload.IsValid()))
	{
		TestEqual(TEXT("Commit summary does not double count payload"), Payload->GetReplicationStats().InstanceCount, uint64(1));
		TestEqual(TEXT("Decoded payload retains logical size"), Payload->GetReplicationStats().TotalInclusive, uint64(500));
	}

	FNetReplicationStats EmptyRPC;
	Events = { MakeEvent(TEXT("Player"), 0, 0, 0, 1), MakeEvent(TEXT("Notify"), 1, 0, 0),
		MakeEvent(TEXT("RPCSize"), 2, 0, 0), MakeEvent(TEXT("FunctionLocator"), 2, 0, 0), MakeEvent(TEXT("FunctionParams"), 2, 0, 0) };
	EmptyRPC.AddPacket(1.0, Events);
	const FNetReplicationNodePtr Notify = FindChild(FindChild(EmptyRPC.GetRPCs(), TEXT("Player")), TEXT("Notify"));
	if (TestTrue(TEXT("Zero-size RPCs remain countable"), Notify.IsValid()))
	{
		TestEqual(TEXT("Zero-size RPC occurrence"), Notify->GetReplicationStats().InstanceCount, uint64(1));
		TestEqual(TEXT("Zero-size RPC payload"), Notify->GetReplicationStats().TotalInclusive, uint64(0));
	}

	FNetReplicationStats Invalid;
	Events = { MakeEvent(TEXT("Player"), 4, 0, 100, 1), MakeEvent(TEXT("Player_State"), 6, 0, 100), MakeEvent(TEXT("Health"), 8, 90, 20) };
	Invalid.AddPacket(1.0, Events);
	TestEqual(TEXT("Reversed event bounds cannot create a wrapped payload"), Invalid.GetObjectTypes()->GetChildren().Num(), 0);

	FNetReplicationNode LargeNode(0, FText::FromString(TEXT("Large")), ENetEventNodeType::NetEvent, 0);
	LargeNode.AddReplicationSample(MAX_uint32, MAX_uint32);
	LargeNode.AddReplicationSample(100, 100);
	TestEqual(TEXT("Totals do not wrap at 32 bits"), LargeNode.GetReplicationStats().TotalInclusive, uint64(MAX_uint32) + 100);
	return true;
}

} // namespace UE::Insights::NetworkingProfiler
#endif
