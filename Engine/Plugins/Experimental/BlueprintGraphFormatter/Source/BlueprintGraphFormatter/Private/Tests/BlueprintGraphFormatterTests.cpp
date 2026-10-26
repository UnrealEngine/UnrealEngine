// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Layout/GraphFormatterCore.h"
#include "SyntheticGraphBuilder.h"

#if WITH_DEV_AUTOMATION_TESTS

#define BGF_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

namespace
{
	FLayoutResult Run(const FSyntheticGraphBuilder& G, const FFormatParams& P)
	{
		FLayoutResult Result;
		FGraphFormatterCore::Format(G.Snapshot, P, Result);
		return Result;
	}

	/** Applies a result to a copy of the snapshot so a second pass can be checked for stability. */
	FGraphSnapshot Applied(const FGraphSnapshot& In, const FLayoutResult& Result)
	{
		FGraphSnapshot Out = In;
		for (const TPair<int32, FVector2f>& Entry : Result.NewPositions)
		{
			Out.Nodes[Entry.Key].Pos = Entry.Value;
		}
		for (const TPair<int32, FSlateRect>& Entry : Result.NewCommentBounds)
		{
			Out.Nodes[Entry.Key].Pos = FVector2f(Entry.Value.Left, Entry.Value.Top);
			Out.Nodes[Entry.Key].Size = FVector2f(Entry.Value.Right - Entry.Value.Left, Entry.Value.Bottom - Entry.Value.Top);
			// The editor measures the title again at the new width; a title that wraps differently changes its height.
			if (Out.Nodes[Entry.Key].TitleHeightAtWidth)
			{
				Out.Nodes[Entry.Key].TitleBarHeight = Out.Nodes[Entry.Key].TitleHeightAtWidth(Out.Nodes[Entry.Key].Size.X);
			}
		}
		for (int32 Index : Result.CommentsToShowBubble)
		{
			Out.Nodes[Index].bBubbleVisible = true;
		}
		// A removed reroute hands every wire into it to everything it fed and shrinks to nothing, as the applier does.
		for (int32 Knot : Result.KnotsToRemove)
		{
			int32 InPin = INDEX_NONE;
			int32 OutPin = INDEX_NONE;
			for (int32 PinIndex : Out.Nodes[Knot].Pins)
			{
				(Out.Pins[PinIndex].bOutput ? OutPin : InPin) = PinIndex;
			}
			if (InPin != INDEX_NONE && OutPin != INDEX_NONE)
			{
				const TArray<int32> Upstreams = Out.Pins[InPin].LinkedTo;
				const TArray<int32> Downstreams = Out.Pins[OutPin].LinkedTo;
				for (int32 Upstream : Upstreams)
				{
					Out.Pins[Upstream].LinkedTo.Remove(InPin);
					for (int32 Downstream : Downstreams)
					{
						Out.Pins[Upstream].LinkedTo.AddUnique(Downstream);
						Out.Pins[Downstream].LinkedTo.AddUnique(Upstream);
					}
				}
				for (int32 Downstream : Downstreams)
				{
					Out.Pins[Downstream].LinkedTo.Remove(OutPin);
				}
			}
			for (int32 PinIndex : Out.Nodes[Knot].Pins)
			{
				Out.Pins[PinIndex].LinkedTo.Reset();
			}
			// The slot stays so indices hold, but nothing is left on the canvas to collide with.
			Out.Nodes[Knot].Kind = EFormatNodeKind::Other;
			Out.Nodes[Knot].bMovable = false;
			Out.Nodes[Knot].Size = FVector2f::ZeroVector;
			Out.Nodes[Knot].Pos = FVector2f(-1.0e6f, -1.0e6f);
		}
		// A new reroute as the editor would spawn it: the measured reroute size with its pins at the measured offset,
		// at a whole-number position because the applier rounds the plan the same way.
		auto SpawnKnot = [&Out](const FVector2f& Pos, bool bExec, int32& OutInPin, int32& OutOutPin)
		{
			FFormatNode Knot;
			Knot.Guid = FGuid::NewGuid();
			Knot.Kind = EFormatNodeKind::Knot;
			Knot.Pos = FVector2f(FMath::RoundToFloat(Pos.X), FMath::RoundToFloat(Pos.Y));
			Knot.Size = Out.KnotSize;
			Knot.DebugTitle = TEXT("Knot");
			const int32 KnotIndex = Out.Nodes.Add(MoveTemp(Knot));
			Out.NodeByGuid.Add(Out.Nodes[KnotIndex].Guid, KnotIndex);
			FFormatPin InPin;
			InPin.OwnerNode = KnotIndex;
			InPin.bExec = bExec;
			InPin.Offset = Out.KnotPinOffset;
			OutInPin = Out.Pins.Add(InPin);
			FFormatPin OutPin;
			OutPin.OwnerNode = KnotIndex;
			OutPin.bOutput = true;
			OutPin.bExec = bExec;
			OutPin.Offset = Out.KnotPinOffset;
			OutOutPin = Out.Pins.Add(OutPin);
			Out.Nodes[KnotIndex].Pins = { OutInPin, OutOutPin };
		};
		// A merge reroute takes every wire into its pin.
		for (const FNewMergeKnot& Merge : Result.NewMergeKnots)
		{
			int32 InIndex = INDEX_NONE;
			int32 OutIndex = INDEX_NONE;
			SpawnKnot(Merge.Pos, Out.Pins[Merge.TargetPin].bExec, InIndex, OutIndex);
			for (int32 Source : Merge.SourcePins)
			{
				Out.Pins[Source].LinkedTo.Remove(Merge.TargetPin);
				Out.Pins[Merge.TargetPin].LinkedTo.Remove(Source);
				Out.Pins[Source].LinkedTo.Add(InIndex);
				Out.Pins[InIndex].LinkedTo.Add(Source);
			}
			Out.Pins[OutIndex].LinkedTo.Add(Merge.TargetPin);
			Out.Pins[Merge.TargetPin].LinkedTo.Add(OutIndex);
		}
		// A planned reroute tree takes over the direct wires it replaces.
		for (const FNewReroute& Reroute : Result.NewReroutes)
		{
			TArray<int32> OutPins;
			for (const FNewRerouteKnot& Planned : Reroute.Knots)
			{
				int32 InIndex = INDEX_NONE;
				int32 OutIndex = INDEX_NONE;
				SpawnKnot(Planned.Pos, Out.Pins[Reroute.SourcePin].bExec, InIndex, OutIndex);
				const int32 Feed = Planned.Parent == INDEX_NONE ? Reroute.SourcePin : OutPins[Planned.Parent];
				Out.Pins[Feed].LinkedTo.Add(InIndex);
				Out.Pins[InIndex].LinkedTo.Add(Feed);
				for (int32 Target : Planned.TargetPins)
				{
					Out.Pins[Reroute.SourcePin].LinkedTo.Remove(Target);
					Out.Pins[Target].LinkedTo.Remove(Reroute.SourcePin);
					Out.Pins[OutIndex].LinkedTo.Add(Target);
					Out.Pins[Target].LinkedTo.Add(OutIndex);
				}
				OutPins.Add(OutIndex);
			}
		}
		return Out;
	}

	/** The real nodes whose wires reach a pin, looking back through reroutes. */
	void CollectUpstreamNodes(const FGraphSnapshot& Snapshot, int32 Pin, TSet<int32>& OutNodes)
	{
		for (int32 Linked : Snapshot.Pins[Pin].LinkedTo)
		{
			const int32 Owner = Snapshot.Pins[Linked].OwnerNode;
			if (Snapshot.Nodes[Owner].Kind != EFormatNodeKind::Knot)
			{
				OutNodes.Add(Owner);
				continue;
			}
			for (int32 KnotPin : Snapshot.Nodes[Owner].Pins)
			{
				if (!Snapshot.Pins[KnotPin].bOutput)
				{
					CollectUpstreamNodes(Snapshot, KnotPin, OutNodes);
				}
			}
		}
	}

	/** Reroutes wired straight into a pin. */
	int32 CountKnotsFeeding(const FGraphSnapshot& Snapshot, int32 Pin)
	{
		int32 Count = 0;
		for (int32 Linked : Snapshot.Pins[Pin].LinkedTo)
		{
			Count += Snapshot.Nodes[Snapshot.Pins[Linked].OwnerNode].Kind == EFormatNodeKind::Knot ? 1 : 0;
		}
		return Count;
	}

	int32 CountKnots(const FLayoutResult& Result)
	{
		int32 Count = 0;
		for (const FNewReroute& Reroute : Result.NewReroutes)
		{
			Count += Reroute.Knots.Num();
		}
		return Count;
	}

	bool IsOnGrid(float V, float Grid)
	{
		return FMath::IsNearlyEqual(FMath::RoundToFloat(V / Grid) * Grid, V, 0.01f);
	}

	bool PositionLess(const FVector2f& A, const FVector2f& B)
	{
		return A.X != B.X ? A.X < B.X : A.Y < B.Y;
	}

	/** Top-left of every live reroute in the snapshot, sorted, so two rounds can be compared. */
	TArray<FVector2f> KnotPositions(const FGraphSnapshot& Snapshot)
	{
		TArray<FVector2f> Out;
		for (const FFormatNode& Node : Snapshot.Nodes)
		{
			if (Node.Kind == EFormatNodeKind::Knot)
			{
				Out.Add(Node.Pos);
			}
		}
		Out.Sort(PositionLess);
		return Out;
	}

	/** Top-left of every reroute a result would create, sorted. */
	TArray<FVector2f> PlannedKnotPositions(const FLayoutResult& Result)
	{
		TArray<FVector2f> Out;
		for (const FNewReroute& Reroute : Result.NewReroutes)
		{
			for (const FNewRerouteKnot& Knot : Reroute.Knots)
			{
				Out.Add(Knot.Pos);
			}
		}
		Out.Sort(PositionLess);
		return Out;
	}

	/** The snapshot with every reroute deleted, each wire handed to whatever fed it, as if the user cleared them. */
	FGraphSnapshot WithoutReroutes(const FGraphSnapshot& In)
	{
		FLayoutResult Removal;
		for (int32 NodeIndex = 0; NodeIndex < In.Nodes.Num(); ++NodeIndex)
		{
			if (In.Nodes[NodeIndex].Kind == EFormatNodeKind::Knot)
			{
				Removal.KnotsToRemove.Add(NodeIndex);
			}
		}
		return Applied(In, Removal);
	}

	/**
	 * Formats, applies the result (moves, deleted reroutes, created reroutes wired into the links they carry), and
	 * formats again, three rounds in all. Rounds two and three must find nothing to do and leave the reroutes where
	 * round one put them.
	 */
	void CheckStableRounds(FAutomationTestBase& Test, const TCHAR* Label, const FSyntheticGraphBuilder& Start, const FFormatParams& P)
	{
		FSyntheticGraphBuilder Round;
		Round.Snapshot = Start.Snapshot;
		TArray<FVector2f> FirstKnots;
		for (int32 RoundIndex = 1; RoundIndex <= 3; ++RoundIndex)
		{
			const FLayoutResult Result = Run(Round, P);
			if (RoundIndex > 1)
			{
				Test.TestTrue(*FString::Printf(TEXT("%s: round %d is empty"), Label, RoundIndex), Result.IsEmpty());
				Test.TestEqual(*FString::Printf(TEXT("%s: round %d creates no reroutes"), Label, RoundIndex), CountKnots(Result), 0);
				Test.TestEqual(*FString::Printf(TEXT("%s: round %d removes no reroutes"), Label, RoundIndex), Result.KnotsToRemove.Num(), 0);
				for (const TPair<int32, FVector2f>& Moved : Result.NewPositions)
				{
					Test.AddInfo(FString::Printf(TEXT("%s: round %d moved %s from %s to %s"), Label, RoundIndex, *Round.Snapshot.Nodes[Moved.Key].DebugTitle,
						*Round.Snapshot.Nodes[Moved.Key].Pos.ToString(), *Moved.Value.ToString()));
				}
			}
			Round.Snapshot = Applied(Round.Snapshot, Result);
			if (RoundIndex == 1)
			{
				FirstKnots = KnotPositions(Round.Snapshot);
			}
			else
			{
				Test.TestTrue(*FString::Printf(TEXT("%s: round %d keeps the reroutes where round 1 put them"), Label, RoundIndex), KnotPositions(Round.Snapshot) == FirstKnots);
			}
		}
	}

	/**
	 * The plan is a function of the wires and the other nodes alone. Formatting the result of a first press with every
	 * reroute deleted must plan the same reroutes and move nothing.
	 */
	void CheckPlanIgnoresReroutes(FAutomationTestBase& Test, const TCHAR* Label, const FSyntheticGraphBuilder& Start, const FFormatParams& P)
	{
		const FLayoutResult First = Run(Start, P);
		FSyntheticGraphBuilder Formatted;
		Formatted.Snapshot = Applied(Start.Snapshot, First);
		FSyntheticGraphBuilder Cleared;
		Cleared.Snapshot = WithoutReroutes(Formatted.Snapshot);
		const FLayoutResult Replanned = Run(Cleared, P);
		Test.TestEqual(*FString::Printf(TEXT("%s: nothing moves when the reroutes are cleared"), Label), Replanned.NewPositions.Num(), 0);
		Test.TestTrue(*FString::Printf(TEXT("%s: the same reroutes are planned without the old ones"), Label), PlannedKnotPositions(Replanned) == KnotPositions(Formatted.Snapshot));
	}

	/** Bus, elbows after a Branch, a net between two blocks, and a comment around the first block. */
	void BuildBusGraph(FSyntheticGraphBuilder& G)
	{
		const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 1, TEXT("Entry"), EFormatNodeKind::Entry);
		const int32 Branch = G.AddExecNode(FVector2f(400.f, 0.f), 3, 1, 0, TEXT("Branch"));
		const int32 A = G.AddExecNode(FVector2f(800.f, 0.f), 1, 1, 0, TEXT("A"));
		const int32 B = G.AddExecNode(FVector2f(800.f, 300.f), 1, 1, 0, TEXT("B"));
		const int32 C = G.AddExecNode(FVector2f(800.f, 600.f), 1, 1, 0, TEXT("C"));
		const int32 Entry2 = G.AddExecNode(FVector2f(0.f, 1600.f), 1, 0, 0, TEXT("Entry2"), EFormatNodeKind::Entry);
		const int32 D = G.AddExecNode(FVector2f(400.f, 1600.f), 1, 1, 0, TEXT("D"));
		G.Snapshot.Nodes[Entry].EventCategory = EEventCategory::Gameplay;
		G.Snapshot.Nodes[Entry2].EventCategory = EEventCategory::Gameplay;
		G.LinkExec(Entry, 0, Branch);
		G.LinkExec(Branch, 0, A);
		G.LinkExec(Branch, 1, B);
		G.LinkExec(Branch, 2, C);
		G.LinkExec(Entry2, 0, D);
		for (int32 Consumer : { Branch, A, B, C, D })
		{
			G.LinkData(Entry, Consumer, 0);
		}
		G.AddComment(FVector2f(-100.f, -150.f), FVector2f(1400.f, 1000.f), { Entry, Branch, A, B, C });
	}

	/** One data output over a Middle node to a Consumer on the same row, so the wire has to be carried around it. */
	void BuildAroundNodeGraph(FSyntheticGraphBuilder& G)
	{
		const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 1, TEXT("Entry"), EFormatNodeKind::Entry);
		const int32 Middle = G.AddExecNode(FVector2f(400.f, 0.f), 1, 3, 0, TEXT("Middle"));
		const int32 Consumer = G.AddExecNode(FVector2f(800.f, 0.f), 1, 1, 0, TEXT("Consumer"));
		G.LinkExec(Entry, 0, Middle);
		G.LinkExec(Middle, 0, Consumer);
		int32 EntryDataOut = INDEX_NONE;
		for (int32 PinIndex : G.Snapshot.Nodes[Entry].Pins)
		{
			if (G.Snapshot.Pins[PinIndex].bOutput && !G.Snapshot.Pins[PinIndex].bExec) { EntryDataOut = PinIndex; }
		}
		int32 ConsumerDataIn = INDEX_NONE;
		for (int32 PinIndex : G.Snapshot.Nodes[Consumer].Pins)
		{
			const FFormatPin& Pin = G.Snapshot.Pins[PinIndex];
			if (!Pin.bOutput && !Pin.bExec) { ConsumerDataIn = PinIndex; }
		}
		G.Link(EntryDataOut, ConsumerDataIn);
	}

	/** One data output feeding three consumers on three rows; with bStray the user's own fan-out reroute carries two of them. */
	void BuildFanOutGraph(FSyntheticGraphBuilder& G, bool bStray)
	{
		const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 1, TEXT("Entry"), EFormatNodeKind::Entry);
		const int32 Branch = G.AddExecNode(FVector2f(400.f, 0.f), 3, 1, 0, TEXT("Branch"));
		const int32 A = G.AddExecNode(FVector2f(800.f, 0.f), 1, 1, 0, TEXT("A"));
		const int32 B = G.AddExecNode(FVector2f(800.f, 300.f), 1, 1, 0, TEXT("B"));
		const int32 C = G.AddExecNode(FVector2f(800.f, 600.f), 1, 1, 0, TEXT("C"));
		G.LinkExec(Entry, 0, Branch);
		G.LinkExec(Branch, 0, A);
		G.LinkExec(Branch, 1, B);
		G.LinkExec(Branch, 2, C);
		int32 EntryDataOut = INDEX_NONE;
		for (int32 PinIndex : G.Snapshot.Nodes[Entry].Pins)
		{
			if (G.Snapshot.Pins[PinIndex].bOutput && !G.Snapshot.Pins[PinIndex].bExec) { EntryDataOut = PinIndex; }
		}
		auto DataIn = [&G](int32 Node)
		{
			for (int32 PinIndex : G.Snapshot.Nodes[Node].Pins)
			{
				if (!G.Snapshot.Pins[PinIndex].bOutput && !G.Snapshot.Pins[PinIndex].bExec) { return PinIndex; }
			}
			return static_cast<int32>(INDEX_NONE);
		};
		G.Link(EntryDataOut, DataIn(A));
		if (bStray)
		{
			const int32 Stray = G.AddKnot(FVector2f(200.f, 900.f));
			G.Link(EntryDataOut, G.Snapshot.Nodes[Stray].Pins[0]);
			G.Link(G.Snapshot.Nodes[Stray].Pins[1], DataIn(B));
			G.Link(G.Snapshot.Nodes[Stray].Pins[1], DataIn(C));
		}
		else
		{
			G.Link(EntryDataOut, DataIn(B));
			G.Link(EntryDataOut, DataIn(C));
		}
	}

	/** Bottom edge of the given nodes after a result is applied. */
	float BlockBottom(const FSyntheticGraphBuilder& G, const FLayoutResult& R, std::initializer_list<int32> Nodes)
	{
		float Bottom = -TNumericLimits<float>::Max();
		for (int32 Node : Nodes)
		{
			Bottom = FMath::Max(Bottom, G.PositionOf(Node, R).Y + G.Snapshot.Nodes[Node].Size.Y);
		}
		return Bottom;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterExecChainTest, "Editor.BlueprintGraphFormatter.ExecChainStraightAndOrdered", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterExecChainTest::RunTest(const FString& Parameters)
{
	FSyntheticGraphBuilder G;
	const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 0, TEXT("Event"), EFormatNodeKind::Entry);
	const int32 A = G.AddExecNode(FVector2f(700.f, 300.f), 1, 0, 0, TEXT("A"));
	const int32 Branch = G.AddExecNode(FVector2f(100.f, -200.f), 2, 1, 0, TEXT("Branch"));
	const int32 B = G.AddExecNode(FVector2f(900.f, 900.f), 1, 0, 0, TEXT("B"));
	const int32 C = G.AddExecNode(FVector2f(905.f, 100.f), 1, 0, 0, TEXT("C"));
	G.LinkExec(Entry, 0, A);
	G.LinkExec(A, 0, Branch);
	G.LinkExec(Branch, 0, B);
	G.LinkExec(Branch, 1, C);

	const FFormatParams P = TestParams();
	const FLayoutResult R = Run(G, P);

	// Every exec target sits right of its source by at least the gap.
	auto CheckEdge = [&](int32 From, int32 OutIndex, int32 To)
	{
		const FVector2f FromPos = G.PositionOf(From, R);
		const FVector2f ToPos = G.PositionOf(To, R);
		TestTrue(TEXT("target right of source"), ToPos.X >= FromPos.X + G.Snapshot.Nodes[From].Size.X + P.ExecGapX - 0.01f);
		return FMath::Abs(G.PinCenter(G.FindPin(From, true, true, OutIndex), R.NewPositions).Y - G.PinCenter(G.FindPin(To, false, true, 0), R.NewPositions).Y);
	};
	TestTrue(TEXT("Entry->A straight"), CheckEdge(Entry, 0, A) < 0.01f);
	TestTrue(TEXT("A->Branch straight"), CheckEdge(A, 0, Branch) < 0.01f);
	TestTrue(TEXT("Branch->B (first output) straight"), CheckEdge(Branch, 0, B) < 0.01f);
	CheckEdge(Branch, 1, C);

	const FVector2f BPos = G.PositionOf(B, R);
	const FVector2f CPos = G.PositionOf(C, R);
	TestEqual(TEXT("branch outputs share a column"), BPos.X, CPos.X);
	TestTrue(TEXT("second output stacked below first"), CPos.Y >= BPos.Y + G.Snapshot.Nodes[B].Size.Y + P.StackGapY - 0.01f);
	TestTrue(TEXT("x snapped"), IsOnGrid(BPos.X, P.GridSize) && IsOnGrid(CPos.X, P.GridSize));
	TestTrue(TEXT("root did not move"), !R.NewPositions.Contains(Entry));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterIdempotenceTest, "Editor.BlueprintGraphFormatter.Idempotence", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterIdempotenceTest::RunTest(const FString& Parameters)
{
	FSyntheticGraphBuilder G;
	const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 0, TEXT("Event"), EFormatNodeKind::Entry);
	const int32 A = G.AddExecNode(FVector2f(500.f, 50.f), 2, 2, 0, TEXT("A"));
	const int32 B = G.AddExecNode(FVector2f(900.f, 400.f), 1, 0, 0, TEXT("B"));
	const int32 P1 = G.AddPureNode(FVector2f(300.f, 300.f), 0, TEXT("Get1"));
	const int32 P2 = G.AddPureNode(FVector2f(300.f, 400.f), 1, TEXT("Add"));
	const int32 P3 = G.AddPureNode(FVector2f(100.f, 500.f), 0, TEXT("Get2"));
	G.LinkExec(Entry, 0, A);
	G.LinkExec(A, 1, B);
	G.LinkData(P1, A, 0);
	G.LinkData(P2, A, 1);
	G.LinkData(P3, P2, 0);
	G.AddComment(FVector2f(-50.f, -100.f), FVector2f(1200.f, 800.f), { Entry, A, B, P1, P2, P3 });
	const int32 Entry2 = G.AddExecNode(FVector2f(0.f, 1200.f), 1, 0, 0, TEXT("Event2"), EFormatNodeKind::Entry);
	const int32 D = G.AddExecNode(FVector2f(400.f, 1200.f), 1, 0, 0, TEXT("D"));
	G.LinkExec(Entry2, 0, D);

	for (int32 Mode = 0; Mode < 2; ++Mode)
	{
		FFormatParams P = TestParams();
		P.bStackedInputs = Mode == 1;
		const FLayoutResult First = Run(G, P);
		TestTrue(TEXT("first pass changed something"), !First.IsEmpty());

		FSyntheticGraphBuilder Second;
		Second.Snapshot = Applied(G.Snapshot, First);
		const FLayoutResult Again = Run(Second, P);
		TestEqual(FString::Printf(TEXT("second pass moves nothing (mode %d): positions"), Mode), Again.NewPositions.Num(), 0);
		TestEqual(FString::Printf(TEXT("second pass moves nothing (mode %d): comments"), Mode), Again.NewCommentBounds.Num(), 0);
		TestEqual(FString::Printf(TEXT("second pass moves nothing (mode %d): bubbles"), Mode), Again.CommentsToShowBubble.Num(), 0);
		TestEqual(FString::Printf(TEXT("second pass moves nothing (mode %d): new reroutes"), Mode), Again.NewReroutes.Num(), 0);
		TestEqual(FString::Printf(TEXT("second pass moves nothing (mode %d): removed reroutes"), Mode), Again.KnotsToRemove.Num(), 0);
		for (const TPair<int32, FVector2f>& Entry2Pos : Again.NewPositions)
		{
			AddInfo(FString::Printf(TEXT("moved again: %s from %s to %s"), *Second.Snapshot.Nodes[Entry2Pos.Key].DebugTitle,
				*Second.Snapshot.Nodes[Entry2Pos.Key].Pos.ToString(), *Entry2Pos.Value.ToString()));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterInputModesTest, "Editor.BlueprintGraphFormatter.InputModes", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterInputModesTest::RunTest(const FString& Parameters)
{
	FSyntheticGraphBuilder G;
	const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 0, TEXT("Event"), EFormatNodeKind::Entry);
	const int32 C = G.AddExecNode(FVector2f(600.f, 0.f), 1, 3, 0, TEXT("Consumer"));
	const int32 I0 = G.AddPureNode(FVector2f(900.f, 900.f), 0, TEXT("In0"));
	const int32 I1 = G.AddPureNode(FVector2f(100.f, 100.f), 1, TEXT("In1"));
	const int32 I2 = G.AddPureNode(FVector2f(200.f, 200.f), 0, TEXT("In2"));
	const int32 Nested = G.AddPureNode(FVector2f(0.f, 900.f), 0, TEXT("Nested"));
	G.LinkExec(Entry, 0, C);
	G.LinkData(I0, C, 0);
	G.LinkData(I1, C, 1);
	G.LinkData(I2, C, 2);
	G.LinkData(Nested, I1, 0);

	// Expanded.
	{
		FFormatParams P = TestParams();
		P.bStackedInputs = false;
		const FLayoutResult R = Run(G, P);
		const FVector2f CPos = G.PositionOf(C, R);
		for (int32 Input : { I0, I1, I2 })
		{
			const FVector2f IPos = G.PositionOf(Input, R);
			const float RightEdge = IPos.X + G.Snapshot.Nodes[Input].Size.X;
			TestTrue(TEXT("expanded: input right edge left of consumer"), RightEdge <= CPos.X - P.InputGapX + 0.01f);
			TestTrue(TEXT("expanded: input right edge within one grid of the gap"), RightEdge >= CPos.X - P.InputGapX - P.GridSize - 0.01f);
		}
		const FVector2f NestedPos = G.PositionOf(Nested, R);
		const FVector2f I1Pos = G.PositionOf(I1, R);
		TestTrue(TEXT("expanded: nested input left of its consumer"), NestedPos.X + G.Snapshot.Nodes[Nested].Size.X <= I1Pos.X - P.InputGapX + 0.01f);
		TestTrue(TEXT("expanded: inputs ordered top to bottom by pin"), G.PositionOf(I0, R).Y <= G.PositionOf(I1, R).Y && G.PositionOf(I1, R).Y <= G.PositionOf(I2, R).Y);
	}
	// Stacked.
	{
		FFormatParams P = TestParams();
		P.bStackedInputs = true;
		const FLayoutResult R = Run(G, P);
		const FVector2f CPos = G.PositionOf(C, R);
		const float CBottom = CPos.Y + G.Snapshot.Nodes[C].Size.Y;
		const FVector2f P0 = G.PositionOf(I0, R);
		const FVector2f P1 = G.PositionOf(I1, R);
		const FVector2f P2 = G.PositionOf(I2, R);
		TestEqual(TEXT("stacked: column shares X (0,1)"), P0.X, P1.X);
		TestEqual(TEXT("stacked: column shares X (1,2)"), P1.X, P2.X);
		TestTrue(TEXT("stacked: column below consumer"), P0.Y >= CBottom + P.StackGapY - 0.01f);
		TestTrue(TEXT("stacked: pin order top to bottom"), P0.Y < P1.Y && P1.Y < P2.Y);
		TestTrue(TEXT("stacked: column left of consumer"), P0.X + G.Snapshot.Nodes[I0].Size.X <= CPos.X - P.InputGapX + 0.01f);
		const FVector2f NestedPos = G.PositionOf(Nested, R);
		TestTrue(TEXT("stacked: depth-2 column further left"), NestedPos.X < P0.X);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterSelectionScopeTest, "Editor.BlueprintGraphFormatter.SelectionScope", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterSelectionScopeTest::RunTest(const FString& Parameters)
{
	FSyntheticGraphBuilder G;
	const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 0, TEXT("Event"), EFormatNodeKind::Entry);
	const int32 A = G.AddExecNode(FVector2f(333.f, 77.f), 1, 0, 0, TEXT("A"));
	const int32 B = G.AddExecNode(FVector2f(1000.f, 500.f), 1, 0, 0, TEXT("B"));
	const int32 Other = G.AddExecNode(FVector2f(13.f, 2000.f), 1, 0, 0, TEXT("Other"), EFormatNodeKind::Entry);
	const int32 OtherChild = G.AddExecNode(FVector2f(777.f, 2222.f), 1, 0, 0, TEXT("OtherChild"));
	G.LinkExec(Entry, 0, A);
	G.LinkExec(A, 0, B);
	G.LinkExec(Other, 0, OtherChild);
	// Selecting one node formats its whole execution path and nothing else.
	G.Select({ B });

	const FLayoutResult R = Run(G, TestParams());
	TestTrue(TEXT("selected block: A formatted"), R.NewPositions.Contains(A));
	TestTrue(TEXT("selected block: B formatted"), R.NewPositions.Contains(B));
	TestFalse(TEXT("other block root untouched"), R.NewPositions.Contains(Other));
	TestFalse(TEXT("other block child untouched"), R.NewPositions.Contains(OtherChild));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterCommentFitTest, "Editor.BlueprintGraphFormatter.CommentFit", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterCommentFitTest::RunTest(const FString& Parameters)
{
	FSyntheticGraphBuilder G;
	const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 0, TEXT("Event"), EFormatNodeKind::Entry);
	const int32 A = G.AddExecNode(FVector2f(400.f, 0.f), 1, 0, 0, TEXT("A"));
	G.LinkExec(Entry, 0, A);
	const int32 Comment = G.AddComment(FVector2f(-500.f, -500.f), FVector2f(3000.f, 3000.f), { Entry, A });

	const FFormatParams P = TestParams();
	const FLayoutResult R = Run(G, P);
	const FSlateRect* Bounds = R.NewCommentBounds.Find(Comment);
	if (!TestNotNull(TEXT("comment was fitted"), Bounds))
	{
		return false;
	}
	FSlateRect Content(TNumericLimits<float>::Max(), TNumericLimits<float>::Max(), -TNumericLimits<float>::Max(), -TNumericLimits<float>::Max());
	for (int32 Node : { Entry, A })
	{
		const FVector2f Pos = G.PositionOf(Node, R);
		const FVector2f Size = G.Snapshot.Nodes[Node].Size;
		Content.Left = FMath::Min(Content.Left, Pos.X);
		Content.Top = FMath::Min(Content.Top, Pos.Y);
		Content.Right = FMath::Max(Content.Right, Pos.X + Size.X);
		Content.Bottom = FMath::Max(Content.Bottom, Pos.Y + Size.Y);
	}
	TestTrue(TEXT("left padding"), Bounds->Left <= Content.Left - P.CommentPaddingX + 0.01f && Bounds->Left > Content.Left - P.CommentPaddingX - P.GridSize - 0.01f);
	TestTrue(TEXT("right padding"), Bounds->Right >= Content.Right + P.CommentPaddingX - 0.01f && Bounds->Right < Content.Right + P.CommentPaddingX + P.GridSize + 0.01f);
	TestTrue(TEXT("top padding includes title bar"), Bounds->Top <= Content.Top - P.CommentPaddingTop - G.Snapshot.Nodes[Comment].TitleBarHeight + 0.01f);
	TestTrue(TEXT("bottom padding"), Bounds->Bottom >= Content.Bottom + P.CommentPaddingBottom - 0.01f);
	TestTrue(TEXT("bubble enabled"), R.CommentsToShowBubble.Contains(Comment));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterBlockStackingTest, "Editor.BlueprintGraphFormatter.BlockStacking", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterBlockStackingTest::RunTest(const FString& Parameters)
{
	FSyntheticGraphBuilder G;
	// Second event starts lower and further right; first event is higher.
	const int32 E1 = G.AddExecNode(FVector2f(100.f, 0.f), 1, 0, 0, TEXT("E1"), EFormatNodeKind::Entry);
	const int32 A1 = G.AddExecNode(FVector2f(500.f, 0.f), 1, 0, 0, TEXT("A1"));
	const int32 E2 = G.AddExecNode(FVector2f(800.f, 2000.f), 1, 0, 0, TEXT("E2"), EFormatNodeKind::Entry);
	const int32 A2 = G.AddExecNode(FVector2f(1200.f, 2000.f), 1, 0, 0, TEXT("A2"));
	G.LinkExec(E1, 0, A1);
	G.LinkExec(E2, 0, A2);

	const FFormatParams P = TestParams();
	const FLayoutResult R = Run(G, P);
	const FVector2f E1Pos = G.PositionOf(E1, R);
	const FVector2f E2Pos = G.PositionOf(E2, R);
	TestEqual(TEXT("blocks share a left column"), E1Pos.X, E2Pos.X);
	TestTrue(TEXT("order preserved"), E2Pos.Y > E1Pos.Y);
	const float Block1Bottom = FMath::Max(E1Pos.Y + G.Snapshot.Nodes[E1].Size.Y, G.PositionOf(A1, R).Y + G.Snapshot.Nodes[A1].Size.Y);
	TestTrue(TEXT("gap is EventColumnGapY within one grid"), E2Pos.Y >= Block1Bottom + P.EventColumnGapY - 0.01f && E2Pos.Y <= Block1Bottom + P.EventColumnGapY + P.GridSize + 0.01f);

	// A comment bubble taller than the gap steps the second block down so the bubble clears the first block.
	constexpr float BubbleHeight = 200.f;
	G.Snapshot.Nodes[E2].BubbleHeight = BubbleHeight;
	const FLayoutResult WithBubble = Run(G, P);
	const FVector2f E2WithBubble = G.PositionOf(E2, WithBubble);
	const float Block1BottomWithBubble = FMath::Max(G.PositionOf(E1, WithBubble).Y + G.Snapshot.Nodes[E1].Size.Y, G.PositionOf(A1, WithBubble).Y + G.Snapshot.Nodes[A1].Size.Y);
	TestTrue(TEXT("bubble clears the block above"), E2WithBubble.Y - BubbleHeight >= Block1BottomWithBubble - 0.01f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterLoopTest, "Editor.BlueprintGraphFormatter.LoopExempt", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterLoopTest::RunTest(const FString& Parameters)
{
	FSyntheticGraphBuilder G;
	const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 0, TEXT("Event"), EFormatNodeKind::Entry);
	const int32 A = G.AddExecNode(FVector2f(400.f, 0.f), 1, 0, 0, TEXT("A"));
	const int32 B = G.AddExecNode(FVector2f(800.f, 0.f), 2, 0, 0, TEXT("B"));
	G.LinkExec(Entry, 0, A);
	G.LinkExec(A, 0, B);
	G.LinkExec(B, 1, A); // back edge

	const FFormatParams P = TestParams();
	const FLayoutResult R = Run(G, P);
	const FVector2f EntryPos = G.PositionOf(Entry, R);
	const FVector2f APos = G.PositionOf(A, R);
	const FVector2f BPos = G.PositionOf(B, R);
	TestTrue(TEXT("forward edge still left to right"), BPos.X > APos.X);
	// A merge push from the back edge would move A right of this column; a loop edge must not.
	const float ExpectedAX = FMath::CeilToFloat((EntryPos.X + G.Snapshot.Nodes[Entry].Size.X + P.ExecGapX) / P.GridSize) * P.GridSize;
	TestEqual(TEXT("loop target stays in the column after its tree parent"), APos.X, ExpectedAX);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterKnotTest, "Editor.BlueprintGraphFormatter.KnotsFollowWires", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterKnotTest::RunTest(const FString& Parameters)
{
	FSyntheticGraphBuilder G;
	const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 0, TEXT("Event"), EFormatNodeKind::Entry);
	const int32 A = G.AddExecNode(FVector2f(900.f, 300.f), 1, 0, 0, TEXT("A"));
	const int32 Knot = G.AddKnot(FVector2f(5000.f, -5000.f));
	G.Link(G.FindPin(Entry, true, true, 0), G.Snapshot.Nodes[Knot].Pins[0]);
	G.Link(G.Snapshot.Nodes[Knot].Pins[1], G.FindPin(A, false, true, 0));

	// With routing off the knot is the user's and only gets spread along the wire.
	FFormatParams P = TestParams();
	P.bRouteWires = false;
	const FLayoutResult R = Run(G, P);
	TestTrue(TEXT("A placed through the knot"), R.NewPositions.Contains(A));
	const FVector2f KnotPos = G.PositionOf(Knot, R);
	const FVector2f EntryPos = G.PositionOf(Entry, R);
	const FVector2f APos = G.PositionOf(A, R);
	TestTrue(TEXT("knot between source and target"), KnotPos.X > EntryPos.X && KnotPos.X < APos.X);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterRerouteTest, "Editor.BlueprintGraphFormatter.WiresRoutedAroundNodes", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterRerouteTest::RunTest(const FString& Parameters)
{
	// Entry -> Middle -> Consumer on one exec row, and Entry's data output feeds Consumer. Middle has
	// enough pins to be taller than the data wire's row, so the wire must be carried around it on reroutes.
	FSyntheticGraphBuilder G;
	const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 1, TEXT("Entry"), EFormatNodeKind::Entry);
	const int32 Middle = G.AddExecNode(FVector2f(400.f, 0.f), 1, 3, 0, TEXT("Middle"));
	const int32 Consumer = G.AddExecNode(FVector2f(800.f, 0.f), 1, 1, 0, TEXT("Consumer"));
	G.LinkExec(Entry, 0, Middle);
	G.LinkExec(Middle, 0, Consumer);
	int32 EntryDataOut = INDEX_NONE;
	for (int32 PinIndex : G.Snapshot.Nodes[Entry].Pins)
	{
		if (G.Snapshot.Pins[PinIndex].bOutput && !G.Snapshot.Pins[PinIndex].bExec) { EntryDataOut = PinIndex; }
	}
	int32 ConsumerDataIn = INDEX_NONE;
	for (int32 PinIndex : G.Snapshot.Nodes[Consumer].Pins)
	{
		const FFormatPin& Pin = G.Snapshot.Pins[PinIndex];
		if (!Pin.bOutput && !Pin.bExec) { ConsumerDataIn = PinIndex; }
	}
	G.Link(EntryDataOut, ConsumerDataIn);

	const FFormatParams P = TestParams();
	const FLayoutResult R = Run(G, P);
	if (!TestEqual(TEXT("one wire rerouted"), R.NewReroutes.Num(), 1))
	{
		return false;
	}
	const FNewReroute& Reroute = R.NewReroutes[0];
	TestEqual(TEXT("reroute is on the entry data wire"), Reroute.SourcePin, EntryDataOut);
	TestTrue(TEXT("at least one knot"), Reroute.Knots.Num() >= 1);
	const FVector2f MiddlePos = G.PositionOf(Middle, R);
	const FSlateRect MiddleRect(MiddlePos.X, MiddlePos.Y, MiddlePos.X + G.Snapshot.Nodes[Middle].Size.X, MiddlePos.Y + G.Snapshot.Nodes[Middle].Size.Y);
	bool bFeedsConsumer = false;
	for (const FNewRerouteKnot& Knot : Reroute.Knots)
	{
		const FSlateRect KnotRect(Knot.Pos.X, Knot.Pos.Y, Knot.Pos.X + G.Snapshot.KnotSize.X, Knot.Pos.Y + G.Snapshot.KnotSize.Y);
		TestFalse(TEXT("knot does not overlap the node it avoids"), KnotRect.Left < MiddleRect.Right && MiddleRect.Left < KnotRect.Right && KnotRect.Top < MiddleRect.Bottom && MiddleRect.Top < KnotRect.Bottom);
		TestTrue(TEXT("knot is below the exec row"), Knot.Pos.Y > MiddleRect.Bottom - 1.f);
		bFeedsConsumer |= Knot.TargetPins.Contains(ConsumerDataIn);
	}
	TestTrue(TEXT("the last knot feeds the consumer pin"), bFeedsConsumer);

	// A second pass over the applied result finds the reroutes already in place and changes nothing.
	FSyntheticGraphBuilder Second;
	Second.Snapshot = Applied(G.Snapshot, R);
	const FLayoutResult Again = Run(Second, P);
	TestEqual(TEXT("second pass adds no reroutes"), CountKnots(Again), 0);
	TestEqual(TEXT("second pass removes no reroutes"), Again.KnotsToRemove.Num(), 0);
	TestEqual(TEXT("second pass moves nothing"), Again.NewPositions.Num(), 0);
	TestTrue(TEXT("second pass is empty, so no transaction opens"), Again.IsEmpty());

	// Reuse by identity: every reroute the first pass created is still there, not removed and not moved. A real
	// reroute widget is smaller than the estimate, and the match must not care.
	const int32 FirstKnotIndex = G.Snapshot.Nodes.Num();
	for (int32 NodeIndex = FirstKnotIndex; NodeIndex < Second.Snapshot.Nodes.Num(); ++NodeIndex)
	{
		FFormatNode& Knot = Second.Snapshot.Nodes[NodeIndex];
		Knot.Size = FVector2f(16.f, 16.f);
		for (int32 PinIndex : Knot.Pins)
		{
			Second.Snapshot.Pins[PinIndex].Offset = Knot.Size * 0.5f;
		}
	}
	const FLayoutResult Measured = Run(Second, P);
	for (int32 NodeIndex = FirstKnotIndex; NodeIndex < Second.Snapshot.Nodes.Num(); ++NodeIndex)
	{
		TestFalse(TEXT("existing reroute is kept"), Measured.KnotsToRemove.Contains(NodeIndex));
		TestFalse(TEXT("existing reroute is not moved"), Measured.NewPositions.Contains(NodeIndex));
	}
	TestEqual(TEXT("measured reroutes: nothing created"), CountKnots(Measured), 0);
	TestTrue(TEXT("measured reroutes: result is empty"), Measured.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterFanOutTest, "Editor.BlueprintGraphFormatter.FanOutUsesOneBus", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterFanOutTest::RunTest(const FString& Parameters)
{
	// One data output feeds three consumers on three rows: the wires share one bus with a reroute per consumer
	// column, and the user's old reroutes on those wires are replaced however they were placed.
	FSyntheticGraphBuilder G;
	const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 1, TEXT("Entry"), EFormatNodeKind::Entry);
	const int32 Branch = G.AddExecNode(FVector2f(400.f, 0.f), 3, 1, 0, TEXT("Branch"));
	const int32 A = G.AddExecNode(FVector2f(800.f, 0.f), 1, 1, 0, TEXT("A"));
	const int32 B = G.AddExecNode(FVector2f(800.f, 300.f), 1, 1, 0, TEXT("B"));
	const int32 C = G.AddExecNode(FVector2f(800.f, 600.f), 1, 1, 0, TEXT("C"));
	G.LinkExec(Entry, 0, Branch);
	G.LinkExec(Branch, 0, A);
	G.LinkExec(Branch, 1, B);
	G.LinkExec(Branch, 2, C);
	int32 EntryDataOut = INDEX_NONE;
	for (int32 PinIndex : G.Snapshot.Nodes[Entry].Pins)
	{
		if (G.Snapshot.Pins[PinIndex].bOutput && !G.Snapshot.Pins[PinIndex].bExec) { EntryDataOut = PinIndex; }
	}
	auto DataIn = [&G](int32 Node)
	{
		for (int32 PinIndex : G.Snapshot.Nodes[Node].Pins)
		{
			if (!G.Snapshot.Pins[PinIndex].bOutput && !G.Snapshot.Pins[PinIndex].bExec) { return PinIndex; }
		}
		return static_cast<int32>(INDEX_NONE);
	};
	// A stray fan-out reroute in the user's graph: entry -> knot -> B and C, and a direct wire to A.
	const int32 Stray = G.AddKnot(FVector2f(200.f, 900.f));
	G.Link(EntryDataOut, G.Snapshot.Nodes[Stray].Pins[0]);
	G.Link(G.Snapshot.Nodes[Stray].Pins[1], DataIn(B));
	G.Link(G.Snapshot.Nodes[Stray].Pins[1], DataIn(C));
	G.Link(EntryDataOut, DataIn(A));

	const FFormatParams P = TestParams();
	const FLayoutResult R = Run(G, P);
	TestTrue(TEXT("the stray reroute is removed"), R.KnotsToRemove.Contains(Stray));
	int32 EntryReroutes = 0;
	for (const FNewReroute& Reroute : R.NewReroutes)
	{
		if (Reroute.SourcePin != EntryDataOut)
		{
			continue;
		}
		++EntryReroutes;
		// Every knot on the bus shares one row, and each knot sits in its own column.
		TSet<float> Rows;
		TSet<float> Columns;
		for (const FNewRerouteKnot& Knot : Reroute.Knots)
		{
			Rows.Add(FMath::RoundToFloat(Knot.Pos.Y));
			Columns.Add(FMath::RoundToFloat(Knot.Pos.X));
		}
		TestEqual(TEXT("one bus row"), Rows.Num(), 1);
		TestEqual(TEXT("one knot per column"), Columns.Num(), Reroute.Knots.Num());
	}
	TestEqual(TEXT("one reroute tree for the fan-out pin"), EntryReroutes, 1);

	FSyntheticGraphBuilder Second;
	Second.Snapshot = Applied(G.Snapshot, R);
	const FLayoutResult Again = Run(Second, P);
	TestEqual(TEXT("second pass adds no reroutes"), CountKnots(Again), 0);
	TestEqual(TEXT("second pass removes no reroutes"), Again.KnotsToRemove.Num(), 0);
	TestEqual(TEXT("second pass moves nothing"), Again.NewPositions.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterMergeKnotTest, "Editor.BlueprintGraphFormatter.MergeRerouteKeepsEveryPath", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterMergeKnotTest::RunTest(const FString& Parameters)
{
	// Entry -> Branch; both outputs run into C. With the user's own merge reroute, and without one, formatting leaves C
	// reachable from both branches through exactly one reroute just left of it, and a second press changes nothing.
	for (int32 Variant = 0; Variant < 2; ++Variant)
	{
		const bool bUserKnot = Variant == 0;
		const TCHAR* Label = bUserKnot ? TEXT("user merge reroute") : TEXT("direct wires");
		FSyntheticGraphBuilder G;
		const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 0, TEXT("Entry"), EFormatNodeKind::Entry);
		const int32 Branch = G.AddExecNode(FVector2f(300.f, 0.f), 2, 1, 0, TEXT("Branch"));
		const int32 A = G.AddExecNode(FVector2f(600.f, 0.f), 1, 0, 0, TEXT("A"));
		const int32 B = G.AddExecNode(FVector2f(600.f, 400.f), 1, 0, 0, TEXT("B"));
		const int32 C = G.AddExecNode(FVector2f(900.f, 0.f), 1, 0, 0, TEXT("C"));
		G.LinkExec(Entry, 0, Branch);
		G.LinkExec(Branch, 0, A);
		G.LinkExec(Branch, 1, B);
		const int32 CIn = G.FindPin(C, false, true, 0);
		int32 UserKnot = INDEX_NONE;
		if (bUserKnot)
		{
			UserKnot = G.AddKnot(FVector2f(750.f, 200.f));
			G.Snapshot.Pins[G.Snapshot.Nodes[UserKnot].Pins[0]].bExec = true;
			G.Snapshot.Pins[G.Snapshot.Nodes[UserKnot].Pins[1]].bExec = true;
			G.Link(G.FindPin(A, true, true, 0), G.Snapshot.Nodes[UserKnot].Pins[0]);
			G.Link(G.FindPin(B, true, true, 0), G.Snapshot.Nodes[UserKnot].Pins[0]);
			G.Link(G.Snapshot.Nodes[UserKnot].Pins[1], CIn);
		}
		else
		{
			G.LinkExec(A, 0, C);
			G.LinkExec(B, 0, C);
		}

		const FFormatParams P = TestParams();
		const FLayoutResult R = Run(G, P);
		if (bUserKnot)
		{
			TestFalse(*FString::Printf(TEXT("%s: the merge reroute is not removed"), Label), R.KnotsToRemove.Contains(UserKnot));
			TestEqual(*FString::Printf(TEXT("%s: no second merge reroute is planned"), Label), R.NewMergeKnots.Num(), 0);
		}
		else
		{
			TestEqual(*FString::Printf(TEXT("%s: one merge reroute is planned"), Label), R.NewMergeKnots.Num(), 1);
		}
		// The Branch's second output gets its elbow reroute; the merged wires into C are the merge pass's alone.
		int32 RoutedIntoMerge = 0;
		for (const FNewReroute& Reroute : R.NewReroutes)
		{
			TestNotEqual(*FString::Printf(TEXT("%s: A's wire is not routed"), Label), Reroute.SourcePin, G.FindPin(A, true, true, 0));
			TestNotEqual(*FString::Printf(TEXT("%s: B's wire is not routed"), Label), Reroute.SourcePin, G.FindPin(B, true, true, 0));
			for (const FNewRerouteKnot& Knot : Reroute.Knots)
			{
				RoutedIntoMerge += Knot.TargetPins.Contains(CIn) ? 1 : 0;
			}
		}
		TestEqual(*FString::Printf(TEXT("%s: no routed reroute tree touches the merge"), Label), RoutedIntoMerge, 0);

		FSyntheticGraphBuilder Second;
		Second.Snapshot = Applied(G.Snapshot, R);
		TSet<int32> Sources;
		CollectUpstreamNodes(Second.Snapshot, CIn, Sources);
		TestTrue(*FString::Printf(TEXT("%s: C still runs after A"), Label), Sources.Contains(A));
		TestTrue(*FString::Printf(TEXT("%s: C still runs after B"), Label), Sources.Contains(B));
		TestEqual(*FString::Printf(TEXT("%s: one reroute feeds C"), Label), CountKnotsFeeding(Second.Snapshot, CIn), 1);

		// The merge reroute sits just left of C, level with C's exec input, with its planned footprint.
		int32 MergeKnot = INDEX_NONE;
		for (int32 Linked : Second.Snapshot.Pins[CIn].LinkedTo)
		{
			MergeKnot = Second.Snapshot.Pins[Linked].OwnerNode;
		}
		const FVector2f CPos = G.PositionOf(C, R);
		const FVector2f KnotPos = Second.Snapshot.Nodes[MergeKnot].Pos;
		TestTrue(*FString::Printf(TEXT("%s: merge reroute is left of C"), Label), KnotPos.X + G.Snapshot.KnotSize.X <= CPos.X + 0.01f);
		TestTrue(*FString::Printf(TEXT("%s: merge reroute is close to C"), Label), CPos.X - KnotPos.X <= G.Snapshot.KnotSize.X + P.GridSize * 2.f + 0.01f);
		const float CInY = CPos.Y + G.Snapshot.Pins[CIn].Offset.Y;
		TestTrue(*FString::Printf(TEXT("%s: merge reroute is on C's exec row"), Label), FMath::Abs(KnotPos.Y + G.Snapshot.KnotPinOffset.Y - CInY) <= 0.51f);

		const FLayoutResult Again = Run(Second, P);
		TestTrue(*FString::Printf(TEXT("%s: second press is empty"), Label), Again.IsEmpty());
		for (const TPair<int32, FVector2f>& Moved : Again.NewPositions)
		{
			AddInfo(FString::Printf(TEXT("%s: moved again: %s to %s"), Label, *Second.Snapshot.Nodes[Moved.Key].DebugTitle, *Moved.Value.ToString()));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterBranchNearSplitTest, "Editor.BlueprintGraphFormatter.BranchStaysBesideItsSplit", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterBranchNearSplitTest::RunTest(const FString& Parameters)
{
	// The True path runs on through two more nodes, the last of which stacks three getters below itself, far to the
	// right. The False path's node goes right under the first True node, not under everything the True path reaches.
	FSyntheticGraphBuilder G;
	const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 0, TEXT("Entry"), EFormatNodeKind::Entry);
	const int32 Branch = G.AddExecNode(FVector2f(300.f, 0.f), 2, 1, 0, TEXT("Branch"));
	const int32 A = G.AddExecNode(FVector2f(600.f, 0.f), 1, 0, 0, TEXT("A"));
	const int32 A2 = G.AddExecNode(FVector2f(900.f, 0.f), 1, 0, 0, TEXT("A2"));
	const int32 A3 = G.AddExecNode(FVector2f(1200.f, 0.f), 1, 3, 0, TEXT("A3"));
	const int32 B = G.AddExecNode(FVector2f(600.f, 900.f), 1, 0, 0, TEXT("B"));
	const int32 G1 = G.AddPureNode(FVector2f(1000.f, 300.f), 0, TEXT("Get1"));
	const int32 G2 = G.AddPureNode(FVector2f(1000.f, 400.f), 0, TEXT("Get2"));
	const int32 G3 = G.AddPureNode(FVector2f(1000.f, 500.f), 0, TEXT("Get3"));
	G.LinkExec(Entry, 0, Branch);
	G.LinkExec(Branch, 0, A);
	G.LinkExec(A, 0, A2);
	G.LinkExec(A2, 0, A3);
	G.LinkExec(Branch, 1, B);
	G.LinkData(G1, A3, 0);
	G.LinkData(G2, A3, 1);
	G.LinkData(G3, A3, 2);

	const FFormatParams P = TestParams();
	const FLayoutResult R = Run(G, P);
	const FVector2f APos = G.PositionOf(A, R);
	const FVector2f BPos = G.PositionOf(B, R);
	TestEqual(TEXT("branch outputs share a column"), BPos.X, APos.X);
	const float ABottom = APos.Y + G.Snapshot.Nodes[A].Size.Y;
	TestTrue(TEXT("B is below A"), BPos.Y >= ABottom + P.BranchGapY - 0.01f);
	TestTrue(TEXT("B sits right under A, within a grid step of the branch gap"), BPos.Y <= ABottom + P.BranchGapY + P.GridSize + 0.01f);
	const float GettersBottom = BlockBottom(G, R, { G1, G2, G3 });
	TestTrue(TEXT("the stacked getters of the last True node reach below B"), GettersBottom > BPos.Y + G.Snapshot.Nodes[B].Size.Y);
	for (int32 Other : { A, A2, A3, G1, G2, G3 })
	{
		const FVector2f OtherPos = G.PositionOf(Other, R);
		const FSlateRect OtherRect(OtherPos.X, OtherPos.Y, OtherPos.X + G.Snapshot.Nodes[Other].Size.X, OtherPos.Y + G.Snapshot.Nodes[Other].Size.Y);
		const FSlateRect BRect(BPos.X, BPos.Y, BPos.X + G.Snapshot.Nodes[B].Size.X, BPos.Y + G.Snapshot.Nodes[B].Size.Y);
		TestFalse(*FString::Printf(TEXT("B does not overlap %s"), *G.Snapshot.Nodes[Other].DebugTitle), FSlateRect::DoRectanglesIntersect(BRect, OtherRect));
	}
	CheckStableRounds(*this, TEXT("branch beside split"), G, P);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterEventOrderTest, "Editor.BlueprintGraphFormatter.EventsSortedByCategory", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterEventOrderTest::RunTest(const FString& Parameters)
{
	// Events placed in the wrong order end up initialization, input, gameplay, user input, visualization.
	FSyntheticGraphBuilder G;
	const int32 Viz = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 0, TEXT("Pulse_VIZ"), EFormatNodeKind::Entry);
	const int32 Click = G.AddExecNode(FVector2f(0.f, 400.f), 1, 0, 0, TEXT("OnButtonClicked"), EFormatNodeKind::Entry);
	const int32 Construct = G.AddExecNode(FVector2f(0.f, 800.f), 1, 0, 0, TEXT("Construct"), EFormatNodeKind::Entry);
	const int32 Init = G.AddExecNode(FVector2f(0.f, 1200.f), 1, 0, 0, TEXT("OnInitialized"), EFormatNodeKind::Entry);
	const int32 Gameplay = G.AddExecNode(FVector2f(0.f, 1600.f), 1, 0, 0, TEXT("HandleItemsUpdated"), EFormatNodeKind::Entry);
	G.Snapshot.Nodes[Viz].EventCategory = EEventCategory::Visualization;
	G.Snapshot.Nodes[Click].EventCategory = EEventCategory::UserInput;
	G.Snapshot.Nodes[Construct].EventCategory = EEventCategory::Initialization;
	G.Snapshot.Nodes[Construct].EventRank = 2;
	G.Snapshot.Nodes[Init].EventCategory = EEventCategory::Initialization;
	G.Snapshot.Nodes[Init].EventRank = 0;
	G.Snapshot.Nodes[Gameplay].EventCategory = EEventCategory::Gameplay;

	FFormatParams P = TestParams();
	P.bSortEventsByCategory = true;
	const FLayoutResult R = Run(G, P);
	const float YInit = G.PositionOf(Init, R).Y;
	const float YConstruct = G.PositionOf(Construct, R).Y;
	const float YGameplay = G.PositionOf(Gameplay, R).Y;
	const float YClick = G.PositionOf(Click, R).Y;
	const float YViz = G.PositionOf(Viz, R).Y;
	TestTrue(TEXT("OnInitialized above Construct"), YInit < YConstruct);
	TestTrue(TEXT("Construct above gameplay"), YConstruct < YGameplay);
	TestTrue(TEXT("gameplay above user input"), YGameplay < YClick);
	TestTrue(TEXT("user input above visualization"), YClick < YViz);

	P.bSortEventsByCategory = false;
	const FLayoutResult Kept = Run(G, P);
	TestTrue(TEXT("sorting off keeps the original order"), G.PositionOf(Viz, Kept).Y < G.PositionOf(Click, Kept).Y);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterKnotCleanupTest, "Editor.BlueprintGraphFormatter.StaleReroutesRemoved", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterKnotCleanupTest::RunTest(const FString& Parameters)
{
	// A pass-through reroute on a wire that is clear without it is removed, so repeated formats converge.
	FSyntheticGraphBuilder G;
	const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 0, TEXT("Event"), EFormatNodeKind::Entry);
	const int32 A = G.AddExecNode(FVector2f(600.f, 0.f), 1, 0, 0, TEXT("A"));
	const int32 Knot = G.AddKnot(FVector2f(300.f, 400.f));
	G.Link(G.FindPin(Entry, true, true, 0), G.Snapshot.Nodes[Knot].Pins[0]);
	G.Link(G.Snapshot.Nodes[Knot].Pins[1], G.FindPin(A, false, true, 0));

	const FFormatParams P = TestParams();
	const FLayoutResult R = Run(G, P);
	TestTrue(TEXT("stale reroute removed"), R.KnotsToRemove.Contains(Knot));
	TestFalse(TEXT("removed reroute is not also repositioned"), R.NewPositions.Contains(Knot));
	TestEqual(TEXT("no new reroutes on a clear wire"), R.NewReroutes.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterBusIdempotenceTest, "Editor.BlueprintGraphFormatter.BusAndElbowsIdempotent", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterBusIdempotenceTest::RunTest(const FString& Parameters)
{
	// One data output feeds a Branch, three consumers on three rows (a bus, elbows after the branch outputs) and a
	// node in a second block (a reroute between blocks), all inside a comment. Pressing again must keep every reroute.
	FSyntheticGraphBuilder G;
	const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 1, TEXT("Entry"), EFormatNodeKind::Entry);
	const int32 Branch = G.AddExecNode(FVector2f(400.f, 0.f), 3, 1, 0, TEXT("Branch"));
	const int32 A = G.AddExecNode(FVector2f(800.f, 0.f), 1, 1, 0, TEXT("A"));
	const int32 B = G.AddExecNode(FVector2f(800.f, 300.f), 1, 1, 0, TEXT("B"));
	const int32 C = G.AddExecNode(FVector2f(800.f, 600.f), 1, 1, 0, TEXT("C"));
	const int32 Entry2 = G.AddExecNode(FVector2f(0.f, 1600.f), 1, 0, 0, TEXT("Entry2"), EFormatNodeKind::Entry);
	const int32 D = G.AddExecNode(FVector2f(400.f, 1600.f), 1, 1, 0, TEXT("D"));
	G.Snapshot.Nodes[Entry].EventCategory = EEventCategory::Gameplay;
	G.Snapshot.Nodes[Entry2].EventCategory = EEventCategory::Gameplay;
	G.LinkExec(Entry, 0, Branch);
	G.LinkExec(Branch, 0, A);
	G.LinkExec(Branch, 1, B);
	G.LinkExec(Branch, 2, C);
	G.LinkExec(Entry2, 0, D);
	for (int32 Consumer : { Branch, A, B, C, D })
	{
		G.LinkData(Entry, Consumer, 0);
	}
	G.AddComment(FVector2f(-100.f, -150.f), FVector2f(1400.f, 1000.f), { Entry, Branch, A, B, C });

	const FFormatParams P = TestParams();
	const FLayoutResult First = Run(G, P);
	TestTrue(TEXT("the first press built a bus and elbows"), CountKnots(First) >= 3);

	FSyntheticGraphBuilder Second;
	Second.Snapshot = Applied(G.Snapshot, First);
	const FLayoutResult Again = Run(Second, P);
	TestEqual(TEXT("second press adds no reroutes"), CountKnots(Again), 0);
	TestEqual(TEXT("second press removes no reroutes"), Again.KnotsToRemove.Num(), 0);
	TestEqual(TEXT("second press moves nothing"), Again.NewPositions.Num(), 0);
	TestEqual(TEXT("second press refits no comment"), Again.NewCommentBounds.Num(), 0);

	FSyntheticGraphBuilder Third;
	Third.Snapshot = Applied(Second.Snapshot, Again);
	const FLayoutResult AgainAgain = Run(Third, P);
	TestTrue(TEXT("third press is empty"), AgainAgain.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterCommentBusStableTest, "Editor.BlueprintGraphFormatter.CommentsAroundBusAreStable", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterCommentBusStableTest::RunTest(const FString& Parameters)
{
	// Comments around blocks that carry planned reroutes. Applied creates real 16 by 16 reroutes while the plan sizes
	// them 42 by 24, so a box sized from the live reroutes on press 2 would differ from press 1. Rounds 2 and 3 must
	// be empty, comment bounds included. Three boxes: one holding the whole bus, one holding only the first and last
	// consumer (the node between them lands inside it), and a small one nested in the first.
	FSyntheticGraphBuilder G;
	const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 1, TEXT("Entry"), EFormatNodeKind::Entry);
	const int32 Branch = G.AddExecNode(FVector2f(400.f, 0.f), 3, 1, 0, TEXT("Branch"));
	const int32 A = G.AddExecNode(FVector2f(800.f, 0.f), 1, 1, 0, TEXT("A"));
	const int32 B = G.AddExecNode(FVector2f(1200.f, 300.f), 1, 1, 0, TEXT("B"));
	const int32 C = G.AddExecNode(FVector2f(800.f, 600.f), 1, 1, 0, TEXT("C"));
	G.Snapshot.Nodes[Entry].EventCategory = EEventCategory::Gameplay;
	G.LinkExec(Entry, 0, Branch);
	G.LinkExec(Branch, 0, A);
	G.LinkExec(Branch, 1, B);
	G.LinkExec(Branch, 2, C);
	for (int32 Consumer : { Branch, A, B, C })
	{
		G.LinkData(Entry, Consumer, 0);
	}
	const int32 Comment0 = G.AddComment(FVector2f(-100.f, -150.f), FVector2f(1900.f, 1000.f), { Entry, Branch, A, B, C });
	const int32 Comment1 = G.AddComment(FVector2f(750.f, -50.f), FVector2f(300.f, 800.f), { A, C });
	const int32 Comment2 = G.AddComment(FVector2f(-50.f, -50.f), FVector2f(600.f, 300.f), { Entry, Branch });

	const FFormatParams P = TestParams();
	TestTrue(TEXT("the first press planned reroutes"), CountKnots(Run(G, P)) >= 2);
	CheckStableRounds(*this, TEXT("comments around a bus"), G, P);

	// The title wraps at the box width. These boxes start wide with a one line title and end narrower, where the
	// title takes two lines. A fit that used the height measured at the old width would sit too low on press 1
	// and move up on press 2. A bubble hangs above the first consumer, and a reroute bus sits inside the boxes.
	G.Snapshot.Nodes[A].BubbleHeight = 46.f;
	for (int32 Comment : { Comment0, Comment1, Comment2 })
	{
		G.Snapshot.Nodes[Comment].TitleBarHeight = 32.f;
		G.Snapshot.Nodes[Comment].TitleHeightAtWidth = [](float BoxWidth) { return BoxWidth < 1800.f ? 64.f : 32.f; };
	}
	CheckStableRounds(*this, TEXT("comments whose title wraps once narrowed"), G, P);

	// The fitted top clears the title at the fitted width, not at the width the box had before.
	const FLayoutResult Fit = Run(G, P);
	const FSlateRect* Fitted = Fit.NewCommentBounds.Find(Comment0);
	TestTrue(TEXT("the outer box was refit"), Fitted != nullptr);
	if (Fitted)
	{
		TestTrue(TEXT("the box is narrower than its old width"), Fitted->Right - Fitted->Left < 1800.f);
		TestTrue(TEXT("the title bar height is the one for the fitted width"), Fitted->Top <= G.PositionOf(Entry, Fit).Y - 64.f - P.CommentPaddingTop + 0.01f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterCommentCenterMembershipTest, "Editor.BlueprintGraphFormatter.CommentTakesNodesWhoseCentersItCovers", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterCommentCenterMembershipTest::RunTest(const FString& Parameters)
{
	// A box drawn by a script from estimated node sizes is shorter than the measured nodes, and its contained list is
	// empty because nobody clicked it. No node fits in whole, yet the box covers both node centers, so it owns them,
	// is fitted around them, and the second press finds nothing to do.
	FSyntheticGraphBuilder G;
	const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 0, TEXT("Entry"), EFormatNodeKind::Entry);
	const int32 A = G.AddExecNode(FVector2f(400.f, 0.f), 1, 1, 0, TEXT("A"));
	G.Snapshot.Nodes[Entry].EventCategory = EEventCategory::Gameplay;
	G.LinkExec(Entry, 0, A);
	const float NodeHeight = G.Snapshot.Nodes[A].Size.Y;
	const float Right = G.Snapshot.Nodes[A].Pos.X + G.Snapshot.Nodes[A].Size.X;
	const int32 Comment = G.AddComment(FVector2f(-20.f, 20.f), FVector2f(Right + 40.f, NodeHeight - 40.f), {});

	const FFormatParams P = TestParams();
	const FLayoutResult R = Run(G, P);
	TestTrue(TEXT("the short box was fitted"), R.NewCommentBounds.Contains(Comment));
	TestEqual(TEXT("both nodes count as its contents"), R.CommentContentCounts.FindRef(Comment), 2);
	CheckStableRounds(*this, TEXT("a box owning nodes by their centers"), G, P);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterLongTitleWidthTest, "Editor.BlueprintGraphFormatter.LongTitleWidensTheBox", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterLongTitleWidthTest::RunTest(const FString& Parameters)
{
	// A long title over a one-node box would wrap into nine lines at the content width. The box widens until the
	// title fits in three lines, and the widened box is stable across presses.
	FSyntheticGraphBuilder G;
	const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 0, TEXT("Entry"), EFormatNodeKind::Entry);
	const int32 A = G.AddExecNode(FVector2f(400.f, 0.f), 1, 1, 0, TEXT("A"));
	G.Snapshot.Nodes[Entry].EventCategory = EEventCategory::Gameplay;
	G.LinkExec(Entry, 0, A);
	const int32 Comment = G.AddComment(G.Snapshot.Nodes[A].Pos - FVector2f(32.f, 64.f), G.Snapshot.Nodes[A].Size + FVector2f(64.f, 96.f), { A });
	G.Snapshot.Nodes[Comment].TitleBarHeight = 198.f;
	G.Snapshot.Nodes[Comment].TitleHeightAtWidth = [](float BoxWidth) { return BoxWidth < 1200.f ? 198.f : 22.f; };

	const FFormatParams P = TestParams();
	const FLayoutResult R = Run(G, P);
	const FSlateRect* Fitted = R.NewCommentBounds.Find(Comment);
	TestTrue(TEXT("the box was refit"), Fitted != nullptr);
	if (Fitted)
	{
		TestTrue(TEXT("the box is wide enough for a short title"), Fitted->Right - Fitted->Left >= 1200.f);
		TestTrue(TEXT("the title bar is the short one"), Fitted->Top >= G.PositionOf(A, R).Y - 22.f - P.CommentPaddingTop - P.GridSize);
	}
	CheckStableRounds(*this, TEXT("a box widened for its title"), G, P);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterEntryDataInputsTest, "Editor.BlueprintGraphFormatter.EntryFedInputsRightOfEntry", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterEntryDataInputsTest::RunTest(const FString& Parameters)
{
	// The entry's data output feeds a getter that feeds the first exec node, and in the shared case a later one too.
	// The getter must sit between the entry and its first consumer, with no data wire running right to left.
	for (int32 Shared = 0; Shared < 2; ++Shared)
	{
		FSyntheticGraphBuilder G;
		const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 1, TEXT("Entry"), EFormatNodeKind::Entry);
		const int32 First = G.AddExecNode(FVector2f(900.f, 400.f), 1, 1, 0, TEXT("First"));
		const int32 Second = G.AddExecNode(FVector2f(1500.f, -300.f), 1, 1, 0, TEXT("Second"));
		const int32 Getter = G.AddPureNode(FVector2f(1100.f, 900.f), 1, TEXT("Getter"));
		G.Snapshot.Nodes[Entry].EventCategory = EEventCategory::Gameplay;
		G.LinkExec(Entry, 0, First);
		G.LinkExec(First, 0, Second);
		G.LinkData(Entry, Getter, 0);
		G.LinkData(Getter, First, 0);
		if (Shared == 1)
		{
			G.LinkData(Getter, Second, 0);
		}

		for (int32 Stacked = 0; Stacked < 2; ++Stacked)
		{
			// Stacked mode hangs a lone input below its consumer by design; only a shared getter has to clear the entry.
			if (Shared == 0 && Stacked == 1)
			{
				continue;
			}
			FFormatParams P = TestParams();
			P.bStackedInputs = Stacked == 1;
			const FLayoutResult R = Run(G, P);
			const FVector2f EntryPos = G.PositionOf(Entry, R);
			const FVector2f GetterPos = G.PositionOf(Getter, R);
			const FString Label = FString::Printf(TEXT(" (shared %d, stacked %d)"), Shared, Stacked);
			TestTrue(TEXT("getter is right of the entry") + Label, GetterPos.X > EntryPos.X + G.Snapshot.Nodes[Entry].Size.X);
			TestTrue(TEXT("getter is left of its first consumer") + Label, GetterPos.X + G.Snapshot.Nodes[Getter].Size.X <= G.PositionOf(First, R).X);

			// Every data wire runs left to right.
			for (int32 PinIndex = 0; PinIndex < G.Snapshot.Pins.Num(); ++PinIndex)
			{
				const FFormatPin& Pin = G.Snapshot.Pins[PinIndex];
				if (!Pin.bOutput || Pin.bExec)
				{
					continue;
				}
				for (int32 Linked : Pin.LinkedTo)
				{
					TestTrue(TEXT("no data wire runs right to left") + Label, G.PinCenter(Linked, R.NewPositions).X >= G.PinCenter(PinIndex, R.NewPositions).X);
				}
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterStartPositionTest, "Editor.BlueprintGraphFormatter.IndependentOfStartPositions", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterStartPositionTest::RunTest(const FString& Parameters)
{
	// A loose exec node with its getter, inside a comment box, next to an event chain. Where those nodes start must
	// not change where anything ends up. The comment keeps its contents list, which is what the editor reports.
	auto Build = [](FSyntheticGraphBuilder& G, bool bScramble, int32& OutComment)
	{
		FRandomStream Stream(4711);
		auto Start = [&](const FVector2f& Original)
		{
			return bScramble ? FVector2f(Stream.FRandRange(3000.f, 8000.f), Stream.FRandRange(-3000.f, 3000.f)) : Original;
		};
		const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 0, TEXT("Entry"), EFormatNodeKind::Entry);
		const int32 A = G.AddExecNode(Start(FVector2f(400.f, 0.f)), 1, 0, 0, TEXT("A"));
		const int32 B = G.AddExecNode(Start(FVector2f(800.f, 0.f)), 1, 0, 0, TEXT("B"));
		const int32 Loose = G.AddExecNode(Start(FVector2f(200.f, 900.f)), 1, 1, 0, TEXT("SetParameter"));
		const int32 Getter = G.AddPureNode(Start(FVector2f(-100.f, 900.f)), 0, TEXT("Getter"));
		G.Snapshot.Nodes[Entry].EventCategory = EEventCategory::Gameplay;
		G.LinkExec(Entry, 0, A);
		G.LinkExec(A, 0, B);
		G.LinkData(Getter, Loose, 0);
		OutComment = G.AddComment(FVector2f(-200.f, 800.f), FVector2f(900.f, 400.f), { Loose, Getter });
	};

	FSyntheticGraphBuilder Ordered;
	FSyntheticGraphBuilder Scrambled;
	int32 CommentA = INDEX_NONE;
	int32 CommentB = INDEX_NONE;
	Build(Ordered, false, CommentA);
	Build(Scrambled, true, CommentB);

	const FFormatParams P = TestParams();
	const FLayoutResult RA = Run(Ordered, P);
	const FLayoutResult RB = Run(Scrambled, P);
	if (!TestEqual(TEXT("same node count"), Ordered.Snapshot.Nodes.Num(), Scrambled.Snapshot.Nodes.Num()))
	{
		return false;
	}
	for (int32 Node = 0; Node < Ordered.Snapshot.Nodes.Num(); ++Node)
	{
		if (Node == CommentA)
		{
			const FSlateRect* BoundsA = RA.NewCommentBounds.Find(Node);
			const FSlateRect* BoundsB = RB.NewCommentBounds.Find(Node);
			if (TestNotNull(TEXT("comment fitted from the ordered start"), BoundsA) && TestNotNull(TEXT("comment fitted from the scrambled start"), BoundsB))
			{
				TestTrue(TEXT("comment box is the same"), FMath::IsNearlyEqual(BoundsA->Left, BoundsB->Left, 0.01f) && FMath::IsNearlyEqual(BoundsA->Top, BoundsB->Top, 0.01f)
					&& FMath::IsNearlyEqual(BoundsA->Right, BoundsB->Right, 0.01f) && FMath::IsNearlyEqual(BoundsA->Bottom, BoundsB->Bottom, 0.01f));
			}
			continue;
		}
		const FVector2f PosA = Ordered.PositionOf(Node, RA);
		const FVector2f PosB = Scrambled.PositionOf(Node, RB);
		TestTrue(*FString::Printf(TEXT("%s ends up in the same place from any start"), *Ordered.Snapshot.Nodes[Node].DebugTitle), PosA.Equals(PosB, 0.01f));
	}
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterStableRoundsTest, "Editor.BlueprintGraphFormatter.RoundsTwoAndThreeAreEmpty", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterStableRoundsTest::RunTest(const FString& Parameters)
{
	// Press the key three times on each graph. The first press may change anything; the next two find the reroutes
	// it made already in place and change nothing, whatever mix of inputs, buses, elbows and comments the graph has.
	for (int32 Stacked = 0; Stacked < 2; ++Stacked)
	{
		FFormatParams P = TestParams();
		P.bStackedInputs = Stacked == 1;
		const FString Mode = Stacked == 1 ? TEXT(" (stacked)") : TEXT(" (expanded)");
		{
			FSyntheticGraphBuilder G;
			BuildBusGraph(G);
			const FString Label = TEXT("bus, elbows, cross-block net, comment") + Mode;
			CheckStableRounds(*this, *Label, G, P);
			CheckPlanIgnoresReroutes(*this, *Label, G, P);
		}
		{
			FSyntheticGraphBuilder G;
			BuildAroundNodeGraph(G);
			const FString Label = TEXT("wire around a node") + Mode;
			CheckStableRounds(*this, *Label, G, P);
			CheckPlanIgnoresReroutes(*this, *Label, G, P);
		}
		{
			FSyntheticGraphBuilder G;
			BuildFanOutGraph(G, true);
			const FString Label = TEXT("fan-out with a stray reroute") + Mode;
			CheckStableRounds(*this, *Label, G, P);
			CheckPlanIgnoresReroutes(*this, *Label, G, P);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterRerouteInvisibleTest, "Editor.BlueprintGraphFormatter.ExistingReroutesDoNotChangeThePlan", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterRerouteInvisibleTest::RunTest(const FString& Parameters)
{
	// The same graph with the user's reroute and with direct wires must plan the same nodes and the same new reroutes.
	const FFormatParams P = TestParams();
	FSyntheticGraphBuilder WithStray;
	FSyntheticGraphBuilder Direct;
	BuildFanOutGraph(WithStray, true);
	BuildFanOutGraph(Direct, false);
	const FLayoutResult RStray = Run(WithStray, P);
	const FLayoutResult RDirect = Run(Direct, P);
	// The stray reroute is the last node, so every other index lines up.
	for (int32 Node = 0; Node < Direct.Snapshot.Nodes.Num(); ++Node)
	{
		TestTrue(*FString::Printf(TEXT("%s ends up in the same place with or without the reroute"), *Direct.Snapshot.Nodes[Node].DebugTitle),
			WithStray.PositionOf(Node, RStray).Equals(Direct.PositionOf(Node, RDirect), 0.01f));
	}
	TestTrue(TEXT("the same reroutes are planned"), PlannedKnotPositions(RStray) == PlannedKnotPositions(RDirect));

	// A user reroute inside a comment box that belongs to another block's wire does not make the box span two blocks.
	FSyntheticGraphBuilder G;
	const int32 Entry1 = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 1, TEXT("Entry1"), EFormatNodeKind::Entry);
	const int32 A1 = G.AddExecNode(FVector2f(400.f, 0.f), 1, 0, 0, TEXT("A1"));
	const int32 Entry2 = G.AddExecNode(FVector2f(0.f, 1600.f), 1, 0, 0, TEXT("Entry2"), EFormatNodeKind::Entry);
	const int32 D = G.AddExecNode(FVector2f(400.f, 1600.f), 1, 1, 0, TEXT("D"));
	G.Snapshot.Nodes[Entry1].EventCategory = EEventCategory::Gameplay;
	G.Snapshot.Nodes[Entry2].EventCategory = EEventCategory::Gameplay;
	G.LinkExec(Entry1, 0, A1);
	G.LinkExec(Entry2, 0, D);
	const int32 Stray = G.AddKnot(FVector2f(200.f, 100.f));
	G.Link(G.FindPin(Entry1, true, false, 1), G.Snapshot.Nodes[Stray].Pins[0]);
	for (int32 PinIndex : G.Snapshot.Nodes[D].Pins)
	{
		const FFormatPin& Pin = G.Snapshot.Pins[PinIndex];
		if (!Pin.bOutput && !Pin.bExec)
		{
			G.Link(G.Snapshot.Nodes[Stray].Pins[1], PinIndex);
		}
	}
	const int32 Comment = G.AddComment(FVector2f(-100.f, -150.f), FVector2f(1000.f, 700.f), { Entry1, A1, Stray });
	const FLayoutResult R = Run(G, P);
	for (const FString& Info : R.Infos)
	{
		TestFalse(TEXT("the comment is not reported as spanning blocks"), Info.Contains(TEXT("spans more than one event block")));
	}
	TestTrue(TEXT("the comment is fitted to its own block"), R.NewCommentBounds.Contains(Comment));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterLooseBlockTest, "Editor.BlueprintGraphFormatter.LooseBlockStacksBelowEvents", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterLooseBlockTest::RunTest(const FString& Parameters)
{
	// A loose exec node inside a comment box (LAYOUT-009): it stacks below the event blocks and its box is left
	// aligned with the column. Where the node and its getter started must not change that.
	FVector2f Placed[2];
	for (int32 Scramble = 0; Scramble < 2; ++Scramble)
	{
		FRandomStream Stream(99);
		auto Start = [&](const FVector2f& Original)
		{
			return Scramble == 1 ? FVector2f(Stream.FRandRange(3000.f, 8000.f), Stream.FRandRange(-3000.f, 3000.f)) : Original;
		};
		FSyntheticGraphBuilder G;
		const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 0, TEXT("Entry"), EFormatNodeKind::Entry);
		const int32 A = G.AddExecNode(FVector2f(400.f, 0.f), 1, 0, 0, TEXT("A"));
		const int32 Loose = G.AddExecNode(Start(FVector2f(200.f, 900.f)), 1, 1, 0, TEXT("SetPlayerParameter"));
		const int32 Getter = G.AddPureNode(Start(FVector2f(-100.f, 900.f)), 0, TEXT("Getter"));
		G.Snapshot.Nodes[Entry].EventCategory = EEventCategory::Gameplay;
		G.LinkExec(Entry, 0, A);
		G.LinkData(Getter, Loose, 0);
		const int32 Comment = G.AddComment(FVector2f(-200.f, 800.f), FVector2f(900.f, 400.f), { Loose, Getter });

		const FFormatParams P = TestParams();
		const FLayoutResult R = Run(G, P);
		const FSlateRect* Box = R.NewCommentBounds.Find(Comment);
		if (!TestNotNull(TEXT("the loose block's comment is fitted"), Box))
		{
			return false;
		}
		const float EventBottom = BlockBottom(G, R, { Entry, A });
		TestTrue(TEXT("the loose block's box starts below the event block"), Box->Top >= EventBottom + P.EventColumnGapY - 0.01f);
		TestTrue(TEXT("the box is left aligned with the event column"), FMath::IsNearlyEqual(Box->Left, G.PositionOf(Entry, R).X, 0.01f));
		Placed[Scramble] = G.PositionOf(Loose, R);
	}
	TestTrue(TEXT("the loose node lands in the same place from any start"), Placed[0].Equals(Placed[1], 0.01f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterBubbleHeadroomTest, "Editor.BlueprintGraphFormatter.BubbleHeadroomBetweenBlocks", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterBubbleHeadroomTest::RunTest(const FString& Parameters)
{
	// A node whose comment bubble hangs above it must leave the bubble clear of the block above, whichever node of
	// the block carries it and whether the block sits in its own box, under a box shared with the next block, or neither.
	constexpr float BubbleHeight = 120.f;
	for (int32 Case = 0; Case < 4; ++Case)
	{
		FSyntheticGraphBuilder G;
		const int32 E1 = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 0, TEXT("E1"), EFormatNodeKind::Entry);
		const int32 A1 = G.AddExecNode(FVector2f(400.f, 0.f), 1, 0, 0, TEXT("A1"));
		const int32 E2 = G.AddExecNode(FVector2f(0.f, 1000.f), 1, 0, 0, TEXT("E2"), EFormatNodeKind::Entry);
		const int32 A2 = G.AddExecNode(FVector2f(400.f, 1000.f), 1, 0, 0, TEXT("A2"));
		const int32 E3 = G.AddExecNode(FVector2f(0.f, 2000.f), 1, 0, 0, TEXT("E3"), EFormatNodeKind::Entry);
		const int32 A3 = G.AddExecNode(FVector2f(400.f, 2000.f), 1, 0, 0, TEXT("A3"));
		for (int32 Entry : { E1, E2, E3 })
		{
			G.Snapshot.Nodes[Entry].EventCategory = EEventCategory::Gameplay;
		}
		G.LinkExec(E1, 0, A1);
		G.LinkExec(E2, 0, A2);
		G.LinkExec(E3, 0, A3);
		int32 Comment = INDEX_NONE;
		switch (Case)
		{
		case 0: // The bubble is on the block's root.
			G.Snapshot.Nodes[E2].BubbleHeight = BubbleHeight;
			break;
		case 1: // The bubble is on a node further down the chain.
			G.Snapshot.Nodes[A2].BubbleHeight = BubbleHeight;
			break;
		case 2: // The block has its own box, which already gives some room above the node.
			G.Snapshot.Nodes[E2].BubbleHeight = BubbleHeight;
			G.Snapshot.Nodes[E3].BubbleHeight = BubbleHeight;
			Comment = G.AddComment(FVector2f(-100.f, 900.f), FVector2f(900.f, 300.f), { E2, A2 });
			break;
		default: // One box over two blocks adds its own title room above the first.
			G.Snapshot.Nodes[E2].BubbleHeight = BubbleHeight;
			G.AddComment(FVector2f(-100.f, 900.f), FVector2f(900.f, 1300.f), { E2, A2, E3, A3 });
			break;
		}

		const FFormatParams P = TestParams();
		const FLayoutResult R = Run(G, P);
		const FString Label = FString::Printf(TEXT(" (case %d)"), Case);
		const float Block1Bottom = BlockBottom(G, R, { E1, A1 });
		const int32 Bubbled = Case == 1 ? A2 : E2;
		TestTrue(TEXT("the bubble clears the block above") + Label, G.PositionOf(Bubbled, R).Y - BubbleHeight >= Block1Bottom - 0.01f);
		if (Case == 2)
		{
			const FSlateRect* Box = R.NewCommentBounds.Find(Comment);
			if (TestNotNull(*(TEXT("the box is fitted") + Label), Box))
			{
				TestTrue(TEXT("the box starts below the block above") + Label, Box->Top >= Block1Bottom - 0.01f);
				TestTrue(TEXT("the third block's bubble clears the box above") + Label, G.PositionOf(E3, R).Y - BubbleHeight >= Box->Bottom - 0.01f);
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterFrozenCommentOverlapTest, "Editor.BlueprintGraphFormatter.FittedBoxOverlapsFrozenBoxIsReported", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterFrozenCommentOverlapTest::RunTest(const FString& Parameters)
{
	// A selection-scoped press fits the selected block's box. A box outside the selection stays put, and a partial
	// overlap between the two must still be reported.
	FSyntheticGraphBuilder G;
	const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 0, TEXT("Event"), EFormatNodeKind::Entry);
	const int32 A = G.AddExecNode(FVector2f(400.f, 0.f), 1, 0, 0, TEXT("A"));
	const int32 Other = G.AddExecNode(FVector2f(1500.f, 100.f), 1, 0, 0, TEXT("Other"), EFormatNodeKind::Entry);
	G.LinkExec(Entry, 0, A);
	G.AddComment(FVector2f(-50.f, -50.f), FVector2f(900.f, 300.f), { Entry, A });
	G.AddComment(FVector2f(300.f, -200.f), FVector2f(1400.f, 600.f), { Other });
	G.Select({ A });

	const FLayoutResult R = Run(G, TestParams());
	bool bReported = false;
	for (const FString& Note : R.Notes)
	{
		bReported |= Note.Contains(TEXT("overlap"));
	}
	TestTrue(TEXT("the fitted box partly overlapping a frozen box is reported"), bReported);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterLargeGraphStableTest, "Editor.BlueprintGraphFormatter.LargeGraphRoundsAreEmpty", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterLargeGraphStableTest::RunTest(const FString& Parameters)
{
	// Several blocks, each ending in an exec node that takes three getters of different widths, so a bus of reroutes
	// carries the narrow ones. Starts, sizes and the first block's row are odd on purpose: the snap to the grid moves a
	// getter and its pin alignment moves it back, which drifted a kept reroute by one unit per press.
	for (int32 Seed = 1; Seed <= 4; ++Seed)
	{
		for (int32 Stacked = 0; Stacked < 2; ++Stacked)
		{
			FRandomStream Stream(Seed * 7919);
			FSyntheticGraphBuilder G;
			const int32 NumBlocks = 5;
			for (int32 Block = 0; Block < NumBlocks; ++Block)
			{
				const float BaseY = (Block == 0 ? -776.f : 1127.f) + Block * 931.f + Stream.RandRange(0, 3) * 7.f;
				const float BaseX = 13.f + Stream.RandRange(0, 5) * 3.f;
				const int32 Entry = G.AddExecNode(FVector2f(BaseX, BaseY), 1, 0, 0, TEXT("Event"), EFormatNodeKind::Entry);
				const int32 A = G.AddExecNode(FVector2f(BaseX + 411.f, BaseY + 37.f), 1, 1, 0, TEXT("A"));
				const int32 Last = G.AddExecNode(FVector2f(BaseX + 903.f, BaseY + 71.f), 0, 3, 0, TEXT("Last"));
				G.Snapshot.Nodes[Entry].EventCategory = EEventCategory::Gameplay;
				G.LinkExec(Entry, 0, A);
				G.LinkExec(A, 0, Last);
				for (int32 Input = 0; Input < 4; ++Input)
				{
					// Half-unit widths put the output pins, and so the planned reroutes, between whole units.
					const FVector2f Size(96.5f + Stream.RandRange(0, 9) * 24.f, 40.f + Stream.RandRange(0, 2) * 12.f);
					const int32 Getter = G.AddNode(EFormatNodeKind::Pure, FVector2f(BaseX - 211.f - Input * 53.f, BaseY + 311.f + Input * 29.f), Size, TEXT("Getter"));
					G.AddPin(Getter, true, false, 0, false);
					G.LinkData(Getter, Input == 3 ? A : Last, Input == 3 ? 0 : Input);
				}
			}
			FFormatParams P = TestParams();
			P.bStackedInputs = Stacked == 1;
			const FString Label = FString::Printf(TEXT("large graph, seed %d, %s"), Seed, Stacked == 1 ? TEXT("stacked") : TEXT("expanded"));
			AddInfo(FString::Printf(TEXT("%s: first press plans %d reroute(s)"), *Label, CountKnots(Run(G, P))));
			CheckStableRounds(*this, *Label, G, P);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterPinWireOrderTest, "Editor.BlueprintGraphFormatter.PinWireOrderDoesNotMatter", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterPinWireOrderTest::RunTest(const FString& Parameters)
{
	// One input pin with two getters wired into it, directly or through reroutes. The pin lists its wires in the order
	// they were made, and rebuilding a reroute puts its wire last. Neither getter may change places because of that.
	for (int32 Mode = 0; Mode < 2; ++Mode)
	{
		FLayoutResult Results[2];
		FSyntheticGraphBuilder Graphs[2];
		for (int32 Reversed = 0; Reversed < 2; ++Reversed)
		{
			FSyntheticGraphBuilder& G = Graphs[Reversed];
			const int32 Entry = G.AddExecNode(FVector2f(0.f, 0.f), 1, 0, 0, TEXT("Event"), EFormatNodeKind::Entry);
			const int32 Consumer = G.AddExecNode(FVector2f(600.f, 0.f), 0, 1, 0, TEXT("Consumer"));
			G.Snapshot.Nodes[Entry].EventCategory = EEventCategory::Gameplay;
			G.LinkExec(Entry, 0, Consumer);
			int32 Getters[2];
			for (int32 i = 0; i < 2; ++i)
			{
				Getters[i] = G.AddNode(EFormatNodeKind::Pure, FVector2f(100.f + i * 40.f, 300.f + i * 100.f), FVector2f(180.f + i * 64.f, 48.f), TEXT("Getter"));
				G.AddPin(Getters[i], true, false, 0, false);
			}
			int32 ConsumerIn = INDEX_NONE;
			for (int32 PinIndex : G.Snapshot.Nodes[Consumer].Pins)
			{
				ConsumerIn = (!G.Snapshot.Pins[PinIndex].bOutput && !G.Snapshot.Pins[PinIndex].bExec) ? PinIndex : ConsumerIn;
			}
			// Reroutes come after every real node, so real node indices match between the two graphs.
			for (int32 Step = 0; Step < 2; ++Step)
			{
				const int32 Getter = Getters[Reversed == 1 ? 1 - Step : Step];
				const int32 GetterOut = G.FindPin(Getter, true, false, 0);
				if (Mode == 1)
				{
					const int32 Knot = G.AddKnot(FVector2f(300.f, 500.f));
					G.Link(GetterOut, G.Snapshot.Nodes[Knot].Pins[0]);
					G.Link(G.Snapshot.Nodes[Knot].Pins[1], ConsumerIn);
				}
				else
				{
					G.Link(GetterOut, ConsumerIn);
				}
			}
			Results[Reversed] = Run(G, TestParams());
		}
		for (int32 Node = 0; Node < 4; ++Node)
		{
			TestTrue(*FString::Printf(TEXT("%s ends up in the same place whichever wire the pin lists first (%s)"), *Graphs[0].Snapshot.Nodes[Node].DebugTitle, Mode == 1 ? TEXT("reroutes") : TEXT("direct")),
				Graphs[0].PositionOf(Node, Results[0]).Equals(Graphs[1].PositionOf(Node, Results[1]), 0.01f));
		}
	}
	return true;
}

// The zoom-independent measurement in FSlateGraphGeometryProvider::Measure has no unit test: it builds Slate node
// widgets off screen and needs a running Slate application, while these tests feed the layout a fake geometry
// provider. A fake that answers differently on alternate calls would only test the fake.

#endif // WITH_DEV_AUTOMATION_TESTS
