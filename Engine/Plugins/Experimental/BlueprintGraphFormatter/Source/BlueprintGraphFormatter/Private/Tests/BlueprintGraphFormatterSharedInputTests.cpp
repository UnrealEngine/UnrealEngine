// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Layout/GraphFormatterCore.h"
#include "SyntheticGraphBuilder.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	/** The 11/09 request graph, OpenTileDetailsPage's entry: a shared input with one input of its own feeds two exec nodes on one row. */
	struct FSharedInputRowGraph
	{
		int32 SetSelected = INDEX_NONE;
		int32 SetController = INDEX_NONE;
		int32 Shared = INDEX_NONE;
	};

	void BuildSharedInputRowGraph(FSyntheticGraphBuilder& G, FSharedInputRowGraph& N)
	{
		const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 1, TEXT("OpenTileDetailsPage"), EFormatNodeKind::Entry);
		N.SetSelected = G.AddExecNode(FVector2f(320.f, 0.f), 1, 1, 0, TEXT("Set Selected Item"));
		N.SetController = G.AddExecNode(FVector2f(640.f, 0.f), 1, 1, 0, TEXT("Set Local Player Controller"));
		const int32 Trigger = G.AddExecNode(FVector2f(960.f, 0.f), 1, 1, 0, TEXT("Trigger Nav by Deep Link"));
		// It starts on the exec row, between the two exec nodes, where the formatter used to leave it.
		N.Shared = G.AddPureNode(FVector2f(480.f, 0.f), 1, TEXT("Get Owning Player"));
		G.LinkExec(Entry, 0, N.SetSelected);
		G.LinkExec(N.SetSelected, 0, N.SetController);
		G.LinkExec(N.SetController, 0, Trigger);
		G.LinkData(Entry, N.SetSelected, 0);
		G.LinkData(Entry, N.Shared, 0);
		G.LinkData(N.Shared, N.SetController, 0);
		G.LinkData(N.Shared, Trigger, 0);
	}

	FLayoutResult FormatSharedInputRow(const FSyntheticGraphBuilder& G)
	{
		FLayoutResult Result;
		FGraphFormatterCore::Format(G.Snapshot, TestParams(), Result);
		return Result;
	}

	FGraphSnapshot WithPositions(const FGraphSnapshot& In, const FLayoutResult& Result)
	{
		FGraphSnapshot Out = In;
		for (const TPair<int32, FVector2f>& Entry : Result.NewPositions)
		{
			Out.Nodes[Entry.Key].Pos = Entry.Value;
		}
		return Out;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterSharedInputOffExecRowTest, "Editor.BlueprintGraphFormatter.SharedInputStaysOffTheIncomingExecWire",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBlueprintGraphFormatterSharedInputOffExecRowTest::RunTest(const FString& Parameters)
{
	FSyntheticGraphBuilder G;
	FSharedInputRowGraph N;
	BuildSharedInputRowGraph(G, N);
	const FLayoutResult R = FormatSharedInputRow(G);

	// The exec wire from Set Selected Item into Set Local Player Controller, and the shared node's body.
	const FVector2f From = G.PinCenter(G.FindPin(N.SetSelected, true, true, 0), R.NewPositions);
	const FVector2f To = G.PinCenter(G.FindPin(N.SetController, false, true, 0), R.NewPositions);
	const FVector2f SharedPos = G.PositionOf(N.Shared, R);
	const FVector2f SharedSize = G.Snapshot.Nodes[N.Shared].Size;
	const float WireTop = FMath::Min(From.Y, To.Y);
	const float WireBottom = FMath::Max(From.Y, To.Y);
	const bool bOnWire = SharedPos.X < To.X && SharedPos.X + SharedSize.X > From.X && SharedPos.Y < WireBottom && SharedPos.Y + SharedSize.Y > WireTop;
	AddInfo(FString::Printf(TEXT("Shared input at %s size %s; exec wire from %s to %s"), *SharedPos.ToString(), *SharedSize.ToString(), *From.ToString(), *To.ToString()));
	TestFalse(TEXT("the shared input does not sit across the incoming exec wire"), bOnWire);

	// It hangs under the row, left of its leftmost consumer, so its wires leave from below the row.
	const FVector2f ConsumerPos = G.PositionOf(N.SetController, R);
	const float ConsumerBottom = ConsumerPos.Y + G.Snapshot.Nodes[N.SetController].Size.Y;
	TestTrue(TEXT("the shared input sits below its leftmost consumer"), SharedPos.Y >= ConsumerBottom + TestParams().StackGapY - 0.01f);
	TestTrue(TEXT("the shared input stays left of its leftmost consumer"), SharedPos.X + SharedSize.X <= ConsumerPos.X + 0.01f);

	// Presses 2 and 3 move nothing. Only positions are carried between presses, so a reroute the router plans comes back every
	// press by construction; the reroute rounds are covered by the stable-rounds tests of the main suite.
	FSyntheticGraphBuilder Round;
	Round.Snapshot = WithPositions(G.Snapshot, R);
	for (int32 Press = 2; Press <= 3; ++Press)
	{
		const FLayoutResult Again = FormatSharedInputRow(Round);
		TestTrue(*FString::Printf(TEXT("press %d moves nothing"), Press), Again.NewPositions.IsEmpty() && Again.NewCommentBounds.IsEmpty());
		for (const TPair<int32, FVector2f>& Moved : Again.NewPositions)
		{
			AddInfo(FString::Printf(TEXT("press %d moved %s to %s"), Press, *Round.Snapshot.Nodes[Moved.Key].DebugTitle, *Moved.Value.ToString()));
		}
		Round.Snapshot = WithPositions(Round.Snapshot, Again);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
