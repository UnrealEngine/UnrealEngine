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

namespace
{
	/** Nodes of the Secondary Text block of an UpdateFonts event, for the checks that name one. */
	struct FSecondaryTextGraph
	{
		int32 Sequence = INDEX_NONE;
		int32 IsValid = INDEX_NONE;
		int32 Get = INDEX_NONE;
		int32 Branch = INDEX_NONE;
		int32 SetFontA = INDEX_NONE;
		int32 SetFontB = INDEX_NONE;
		int32 SetFontC = INDEX_NONE;
		int32 MobileA = INDEX_NONE;
		int32 MobileB = INDEX_NONE;
		int32 MobileC = INDEX_NONE;
		int32 SetTransform = INDEX_NONE;
		int32 SharedTokens = INDEX_NONE;
		int32 HeaderFont = INDEX_NONE;
		/** The last Select of the multiplier chain, feeding both MobileA and MobileB. */
		int32 MultiplierSelect = INDEX_NONE;
		/** The Text Transform Policy Override getter, feeding SetTransform. */
		int32 PolicyGetter = INDEX_NONE;
		/** With split boxes: the Not Equal (Enum) that also reads PolicyGetter and feeds the Branch. */
		int32 PolicyCompare = INDEX_NONE;
		/** With split boxes: the Select under Header Font and the enum literal under it, which also feed a Set Font directly. */
		int32 HeaderSelect = INDEX_NONE;
		int32 HeaderLiteral = INDEX_NONE;
		/** With split boxes: the box around the Is Valid chain and the box around the GET chain. */
		int32 AddSupportBox = INDEX_NONE;
		int32 SecondaryBox = INDEX_NONE;
	};

	/**
	 * The Secondary Text block: a Sequence with an Is Valid chain, a GET row and a Branch row, inputs scattered.
	 * The shared self Text getter is left out. With bSplitBoxes it gets the editor graph's two comment boxes.
	 */
	void BuildSecondaryTextGraph(FSyntheticGraphBuilder& G, FSecondaryTextGraph& N, bool bSplitBoxes = false)
	{
		// The editor measures a reroute before the first press, so the plan is made with that size.
		G.Snapshot.KnotSize = FVector2f(16.f, 16.f);
		G.Snapshot.KnotPinOffset = G.Snapshot.KnotSize * 0.5f;
		TArray<int32> All;
		auto Exec = [&G, &All](float X, float Y, int32 ExecOuts, int32 DataIns, const TCHAR* Title, EFormatNodeKind Kind = EFormatNodeKind::Exec)
		{
			const int32 Node = G.AddExecNode(FVector2f(X, Y), ExecOuts, DataIns, 0, Title, Kind);
			All.Add(Node);
			return Node;
		};
		auto Pure = [&G, &All](float X, float Y, int32 DataIns, const TCHAR* Title)
		{
			const int32 Node = G.AddPureNode(FVector2f(X, Y), DataIns, Title);
			All.Add(Node);
			return Node;
		};

		const int32 Entry = Exec(0.f, 100.f, 1, 0, TEXT("UpdateFonts"), EFormatNodeKind::Entry);
		N.Sequence = Exec(130.f, 100.f, 3, 0, TEXT("Sequence"));
		N.IsValid = Exec(390.f, 100.f, 2, 1, TEXT("Is Valid"));
		N.SetFontA = Exec(1200.f, 95.f, 1, 2, TEXT("Set Font"));
		N.MobileA = Exec(1950.f, 95.f, 1, 2, TEXT("Set Mobile Font Size Multiplier"));
		N.SetFontB = Exec(1200.f, 210.f, 1, 2, TEXT("Set Font"));
		N.MobileB = Exec(1950.f, 210.f, 1, 2, TEXT("Set Mobile Font Size Multiplier"));
		N.Get = Exec(390.f, 200.f, 2, 0, TEXT("GET"));
		N.SetFontC = Exec(750.f, 185.f, 1, 2, TEXT("Set Font"));
		N.MobileC = Exec(1000.f, 185.f, 1, 2, TEXT("Set Mobile Font Size Multiplier"));
		N.Branch = Exec(390.f, 470.f, 2, 1, TEXT("Branch"));
		N.SetTransform = Exec(620.f, 450.f, 1, 2, TEXT("Set Transform Policy"));
		G.Snapshot.Nodes[Entry].EventCategory = EEventCategory::Gameplay;
		G.LinkExec(Entry, 0, N.Sequence);
		G.LinkExec(N.Sequence, 0, N.IsValid);
		G.LinkExec(N.Sequence, 1, N.Get);
		G.LinkExec(N.Sequence, 2, N.Branch);
		G.LinkExec(N.IsValid, 0, N.SetFontA);
		G.LinkExec(N.SetFontA, 0, N.MobileA);
		G.LinkExec(N.IsValid, 1, N.SetFontB);
		G.LinkExec(N.SetFontB, 0, N.MobileB);
		G.LinkExec(N.Get, 0, N.SetFontC);
		G.LinkExec(N.SetFontC, 0, N.MobileC);
		G.LinkExec(N.Branch, 0, N.SetTransform);

		// Shared Tokens feeds Is Valid and Header Font at Size Of, which feeds both top Set Font nodes.
		const int32 FirstOfAddSupport = All.Num();
		N.SharedTokens = Pure(300.f, 130.f, 0, TEXT("Shared Tokens"));
		N.HeaderFont = Pure(1050.f, 150.f, 2, TEXT("Header Font at Size Of"));
		G.LinkData(N.SharedTokens, N.IsValid, 0);
		G.LinkData(N.SharedTokens, N.HeaderFont, 0);
		G.LinkData(N.HeaderFont, N.SetFontA, 1);
		G.LinkData(N.HeaderFont, N.SetFontB, 1);

		// Two Selects pick the primary font by button size; the last one sets the size source.
		const int32 PrimarySmall = Pure(700.f, 170.f, 0, TEXT("Small Primary Font"));
		const int32 PrimaryMedium = Pure(700.f, 210.f, 0, TEXT("Medium Primary Font"));
		const int32 PrimaryLarge = Pure(800.f, 260.f, 0, TEXT("Large Primary Font"));
		const int32 ButtonSizeP1 = Pure(600.f, 300.f, 0, TEXT("Button Size"));
		const int32 LiteralP1 = Pure(550.f, 350.f, 0, TEXT("Literal enum Medium"));
		const int32 CompareP1 = Pure(700.f, 320.f, 2, TEXT("=="));
		const int32 SelectP1 = Pure(800.f, 180.f, 3, TEXT("Select"));
		const int32 ButtonSizeP2 = Pure(700.f, 400.f, 0, TEXT("Button Size"));
		const int32 LiteralP2 = Pure(650.f, 430.f, 0, TEXT("Literal enum Large"));
		const int32 CompareP2 = Pure(850.f, 330.f, 2, TEXT("=="));
		const int32 SelectP2 = Pure(950.f, 250.f, 3, TEXT("Select"));
		G.LinkData(ButtonSizeP1, CompareP1, 0);
		G.LinkData(LiteralP1, CompareP1, 1);
		G.LinkData(PrimarySmall, SelectP1, 0);
		G.LinkData(PrimaryMedium, SelectP1, 1);
		G.LinkData(CompareP1, SelectP1, 2);
		G.LinkData(ButtonSizeP2, CompareP2, 0);
		G.LinkData(LiteralP2, CompareP2, 1);
		G.LinkData(SelectP1, SelectP2, 0);
		G.LinkData(PrimaryLarge, SelectP2, 1);
		G.LinkData(CompareP2, SelectP2, 2);
		G.LinkData(SelectP2, N.HeaderFont, 1);
		N.HeaderSelect = SelectP2;
		N.HeaderLiteral = LiteralP2;
		if (bSplitBoxes)
		{
			G.LinkData(SelectP2, N.SetFontB, 0);
		}

		// The multiplier chain sits below the second row and feeds the Set Mobile Font Size Multiplier of both top rows.
		const int32 MultiplierSmall = Pure(1500.f, 300.f, 0, TEXT("Mobile Font Size Multiplier Small"));
		const int32 MultiplierMedium = Pure(1500.f, 340.f, 0, TEXT("Mobile Font Size Multiplier Medium"));
		const int32 ButtonSizeM1 = Pure(1450.f, 400.f, 0, TEXT("Button Size"));
		const int32 LiteralM1 = Pure(1400.f, 430.f, 0, TEXT("Literal enum Medium"));
		const int32 CompareM1 = Pure(1550.f, 380.f, 2, TEXT("=="));
		const int32 SelectM1 = Pure(1700.f, 280.f, 3, TEXT("Select"));
		const int32 MultiplierLarge = Pure(1600.f, 500.f, 0, TEXT("Mobile Font Size Multiplier Large"));
		const int32 ButtonSizeM2 = Pure(1550.f, 560.f, 0, TEXT("Button Size"));
		const int32 LiteralM2 = Pure(1500.f, 590.f, 0, TEXT("Literal enum Large"));
		const int32 CompareM2 = Pure(1650.f, 550.f, 2, TEXT("=="));
		N.MultiplierSelect = Pure(1900.f, 330.f, 3, TEXT("Select"));
		G.LinkData(ButtonSizeM1, CompareM1, 0);
		G.LinkData(LiteralM1, CompareM1, 1);
		G.LinkData(MultiplierSmall, SelectM1, 0);
		G.LinkData(MultiplierMedium, SelectM1, 1);
		G.LinkData(CompareM1, SelectM1, 2);
		G.LinkData(ButtonSizeM2, CompareM2, 0);
		G.LinkData(LiteralM2, CompareM2, 1);
		G.LinkData(SelectM1, N.MultiplierSelect, 0);
		G.LinkData(MultiplierLarge, N.MultiplierSelect, 1);
		G.LinkData(CompareM2, N.MultiplierSelect, 2);
		G.LinkData(N.MultiplierSelect, N.MobileA, 1);
		G.LinkData(N.MultiplierSelect, N.MobileB, 1);

		// The GET row: a font Select for its Set Font and a multiplier Select for its Set Mobile Font Size Multiplier.
		const int32 FirstOfSecondary = All.Num();
		const int32 SecondaryLarge = Pure(400.f, 520.f, 0, TEXT("Large Secondary Font"));
		const int32 SecondaryMedium = Pure(400.f, 560.f, 0, TEXT("Medium Secondary Font"));
		const int32 SecondarySmall = Pure(400.f, 600.f, 0, TEXT("Small Secondary Font"));
		const int32 ButtonSizeS = Pure(400.f, 640.f, 0, TEXT("Button Size"));
		const int32 SelectSecondary = Pure(600.f, 540.f, 4, TEXT("Select"));
		G.LinkData(SecondaryLarge, SelectSecondary, 0);
		G.LinkData(SecondaryMedium, SelectSecondary, 1);
		G.LinkData(SecondarySmall, SelectSecondary, 2);
		G.LinkData(ButtonSizeS, SelectSecondary, 3);
		G.LinkData(SelectSecondary, N.SetFontC, 1);
		const int32 MultiplierSecondaryLarge = Pure(900.f, 700.f, 0, TEXT("Mobile Font Size Multiplier Secondary Large"));
		const int32 MultiplierSecondarySmall = Pure(900.f, 740.f, 0, TEXT("Mobile Font Size Multiplier Secondary Small"));
		const int32 ButtonSizeSM = Pure(900.f, 780.f, 0, TEXT("Button Size"));
		const int32 SelectSM1 = Pure(1100.f, 720.f, 3, TEXT("Select"));
		const int32 MultiplierSecondaryOverride = Pure(1100.f, 820.f, 0, TEXT("Mobile Font Size Multiplier Secondary Override"));
		const int32 OverrideDefaultMultiplier = Pure(1100.f, 860.f, 0, TEXT("Override Default Mobile Font Size Multiplier"));
		const int32 SelectSM2 = Pure(1300.f, 760.f, 3, TEXT("Select"));
		G.LinkData(MultiplierSecondaryLarge, SelectSM1, 0);
		G.LinkData(MultiplierSecondarySmall, SelectSM1, 1);
		G.LinkData(ButtonSizeSM, SelectSM1, 2);
		G.LinkData(SelectSM1, SelectSM2, 0);
		G.LinkData(MultiplierSecondaryOverride, SelectSM2, 1);
		G.LinkData(OverrideDefaultMultiplier, SelectSM2, 2);
		G.LinkData(SelectSM2, N.MobileC, 1);

		const int32 EndOfSecondary = All.Num();

		// The Branch condition and the policy getter, which the editor leaves at the very bottom.
		N.PolicyGetter = Pure(400.f, 1500.f, 0, TEXT("Text Transform Policy Override"));
		if (bSplitBoxes)
		{
			// The getter also feeds a Not Equal (Enum) whose result is the Branch condition.
			N.PolicyCompare = Pure(150.f, 540.f, 2, TEXT("Not Equal (Enum)"));
			G.LinkData(N.PolicyGetter, N.PolicyCompare, 0);
			G.LinkData(N.PolicyCompare, N.Branch, 0);
		}
		else
		{
			const int32 OverrideDefaultPolicy = Pure(150.f, 540.f, 0, TEXT("Override Default Text Transform Policy"));
			G.LinkData(OverrideDefaultPolicy, N.Branch, 0);
		}
		G.LinkData(N.PolicyGetter, N.SetTransform, 1);

		if (!bSplitBoxes)
		{
			G.AddComment(FVector2f(-50.f, -100.f), FVector2f(2600.f, 1800.f), All);
			return;
		}
		// Each box starts small and away from every node, so only the nodes it names are inside it.
		TArray<int32> AddSupport = { N.IsValid, N.SetFontA, N.MobileA, N.SetFontB, N.MobileB };
		TArray<int32> Secondary = { N.Get, N.SetFontC, N.MobileC };
		for (int32 i = FirstOfAddSupport; i < FirstOfSecondary; ++i)
		{
			AddSupport.Add(All[i]);
		}
		for (int32 i = FirstOfSecondary; i < EndOfSecondary; ++i)
		{
			Secondary.Add(All[i]);
		}
		N.AddSupportBox = G.AddComment(FVector2f(-300.f, -300.f), FVector2f(64.f, 64.f), AddSupport);
		N.SecondaryBox = G.AddComment(FVector2f(-300.f, 2400.f), FVector2f(64.f, 64.f), Secondary);
	}

	/** One link drawn as a straight line between two pin centers; a reroute splits a wire into several. */
	struct FWireSegment
	{
		int32 FromPin = INDEX_NONE;
		int32 ToPin = INDEX_NONE;
		bool bExec = false;
		FVector2f A = FVector2f::ZeroVector;
		FVector2f B = FVector2f::ZeroVector;
	};

	/** A node a wire can pass behind: placed, and not a comment box, a reroute or an unread node. */
	bool IsRealNode(const FFormatNode& Node)
	{
		const bool bKind = Node.Kind == EFormatNodeKind::Entry || Node.Kind == EFormatNodeKind::Exec || Node.Kind == EFormatNodeKind::Pure;
		return bKind && Node.Size.X > 0.f;
	}

	TArray<FWireSegment> WireSegments(const FSyntheticGraphBuilder& G)
	{
		TArray<FWireSegment> Segments;
		for (int32 PinIndex = 0; PinIndex < G.Snapshot.Pins.Num(); ++PinIndex)
		{
			const FFormatPin& Pin = G.Snapshot.Pins[PinIndex];
			if (!Pin.bOutput)
			{
				continue;
			}
			for (int32 Linked : Pin.LinkedTo)
			{
				FWireSegment Segment;
				Segment.FromPin = PinIndex;
				Segment.ToPin = Linked;
				Segment.bExec = Pin.bExec;
				Segment.A = G.PinPos(PinIndex);
				Segment.B = G.PinPos(Linked);
				Segments.Add(Segment);
			}
		}
		return Segments;
	}

	float Orientation(const FVector2f& Origin, const FVector2f& A, const FVector2f& B)
	{
		return (A.X - Origin.X) * (B.Y - Origin.Y) - (A.Y - Origin.Y) * (B.X - Origin.X);
	}

	/** True when two wires cross each other. Wires that meet at a shared end, a reroute or a pin, only join. */
	bool WiresCross(const FWireSegment& P, const FWireSegment& Q)
	{
		constexpr float JoinTolerance = 0.5f;
		if (P.A.Equals(Q.A, JoinTolerance) || P.A.Equals(Q.B, JoinTolerance) || P.B.Equals(Q.A, JoinTolerance) || P.B.Equals(Q.B, JoinTolerance))
		{
			return false;
		}
		const float D1 = Orientation(P.A, P.B, Q.A);
		const float D2 = Orientation(P.A, P.B, Q.B);
		const float D3 = Orientation(Q.A, Q.B, P.A);
		const float D4 = Orientation(Q.A, Q.B, P.B);
		return ((D1 > 0.f && D2 < 0.f) || (D1 < 0.f && D2 > 0.f)) && ((D3 > 0.f && D4 < 0.f) || (D3 < 0.f && D4 > 0.f));
	}

	/** True when the segment runs through the rectangle's interior (Liang-Barsky); touching an edge does not count. */
	bool SegmentThroughRect(const FVector2f& A, const FVector2f& B, const FSlateRect& Rect)
	{
		const FVector2f Delta = B - A;
		const float Direction[4] = { -Delta.X, Delta.X, -Delta.Y, Delta.Y };
		const float Distance[4] = { A.X - Rect.Left, Rect.Right - A.X, A.Y - Rect.Top, Rect.Bottom - A.Y };
		float Enter = 0.f;
		float Leave = 1.f;
		for (int32 Side = 0; Side < 4; ++Side)
		{
			if (FMath::IsNearlyZero(Direction[Side]))
			{
				if (Distance[Side] < 0.f)
				{
					return false;
				}
				continue;
			}
			const float T = Distance[Side] / Direction[Side];
			if (Direction[Side] < 0.f)
			{
				if (T > Leave)
				{
					return false;
				}
				Enter = FMath::Max(Enter, T);
			}
			else
			{
				if (T < Enter)
				{
					return false;
				}
				Leave = FMath::Min(Leave, T);
			}
		}
		return Enter < Leave;
	}

	/** Wires of one kind that run behind a node they do not start or end at; every one is reported. */
	int32 CountWiresThroughNodes(FAutomationTestBase& Test, const TCHAR* Label, const FSyntheticGraphBuilder& G, bool bExec)
	{
		constexpr float Inset = 2.f;
		int32 Count = 0;
		for (const FWireSegment& Wire : WireSegments(G))
		{
			if (Wire.bExec != bExec)
			{
				continue;
			}
			const int32 FromOwner = G.Snapshot.Pins[Wire.FromPin].OwnerNode;
			const int32 ToOwner = G.Snapshot.Pins[Wire.ToPin].OwnerNode;
			for (int32 NodeIndex = 0; NodeIndex < G.Snapshot.Nodes.Num(); ++NodeIndex)
			{
				if (NodeIndex == FromOwner || NodeIndex == ToOwner || !IsRealNode(G.Snapshot.Nodes[NodeIndex]))
				{
					continue;
				}
				const FSlateRect Rect = G.RectOf(NodeIndex);
				const FSlateRect Inner(Rect.Left + Inset, Rect.Top + Inset, Rect.Right - Inset, Rect.Bottom - Inset);
				if (SegmentThroughRect(Wire.A, Wire.B, Inner))
				{
					++Count;
					Test.AddError(FString::Printf(TEXT("%s: %s wire from '%s' to '%s' runs behind '%s'"), Label, bExec ? TEXT("exec") : TEXT("data"),
						*G.Snapshot.Nodes[FromOwner].DebugTitle, *G.Snapshot.Nodes[ToOwner].DebugTitle, *G.Snapshot.Nodes[NodeIndex].DebugTitle));
				}
			}
		}
		return Count;
	}

	/** Points of every wire into a data input pin, source output first, one path per link, reroutes included. */
	TArray<TArray<FVector2f>> DataPathsInto(const FSyntheticGraphBuilder& G, int32 ConsumerPin)
	{
		TArray<TArray<FVector2f>> Paths;
		for (int32 Linked : G.Snapshot.Pins[ConsumerPin].LinkedTo)
		{
			TArray<FVector2f> Path;
			Path.Add(G.PinPos(ConsumerPin));
			int32 Cursor = Linked;
			for (int32 Depth = 0; Depth <= G.Snapshot.Nodes.Num(); ++Depth)
			{
				Path.Insert(G.PinPos(Cursor), 0);
				const int32 Owner = G.Snapshot.Pins[Cursor].OwnerNode;
				if (G.Snapshot.Nodes[Owner].Kind != EFormatNodeKind::Knot)
				{
					break;
				}
				int32 Upstream = INDEX_NONE;
				for (int32 KnotPin : G.Snapshot.Nodes[Owner].Pins)
				{
					if (!G.Snapshot.Pins[KnotPin].bOutput && !G.Snapshot.Pins[KnotPin].LinkedTo.IsEmpty())
					{
						Upstream = G.Snapshot.Pins[KnotPin].LinkedTo[0];
					}
				}
				if (Upstream == INDEX_NONE)
				{
					break;
				}
				Cursor = Upstream;
			}
			Paths.Add(MoveTemp(Path));
		}
		return Paths;
	}

	/**
	 * A wire takes the shortest straight path: it only moves right and stays in the band between
	 * its source row and its input row.
	 */
	bool IsShortestStraightPath(const TArray<FVector2f>& Path)
	{
		constexpr float Tolerance = 1.f;
		const float MinY = FMath::Min(Path[0].Y, Path.Last().Y) - Tolerance;
		const float MaxY = FMath::Max(Path[0].Y, Path.Last().Y) + Tolerance;
		for (int32 i = 0; i < Path.Num(); ++i)
		{
			if (Path[i].Y < MinY || Path[i].Y > MaxY || (i > 0 && Path[i].X < Path[i - 1].X - Tolerance))
			{
				return false;
			}
		}
		return true;
	}

	int32 CountDataWiresNotShortest(FAutomationTestBase& Test, const TCHAR* Label, const FSyntheticGraphBuilder& G)
	{
		int32 Count = 0;
		for (int32 PinIndex = 0; PinIndex < G.Snapshot.Pins.Num(); ++PinIndex)
		{
			const FFormatPin& Pin = G.Snapshot.Pins[PinIndex];
			if (Pin.bOutput || Pin.bExec || !IsRealNode(G.Snapshot.Nodes[Pin.OwnerNode]))
			{
				continue;
			}
			for (const TArray<FVector2f>& Path : DataPathsInto(G, PinIndex))
			{
				if (!IsShortestStraightPath(Path))
				{
					++Count;
					Test.AddError(FString::Printf(TEXT("%s: the wire into '%s' from %s to %s is not a shortest straight path (%d points)"), Label,
						*G.Snapshot.Nodes[Pin.OwnerNode].DebugTitle, *Path[0].ToString(), *Path.Last().ToString(), Path.Num()));
				}
			}
		}
		return Count;
	}

	/** The reroutes of one wire tree: every reroute reachable from another through reroute-to-reroute links. */
	TArray<TArray<int32>> RerouteRuns(const FSyntheticGraphBuilder& G)
	{
		TArray<TArray<int32>> Runs;
		TSet<int32> Seen;
		for (int32 Start = 0; Start < G.Snapshot.Nodes.Num(); ++Start)
		{
			if (G.Snapshot.Nodes[Start].Kind != EFormatNodeKind::Knot || G.Snapshot.Nodes[Start].Size.X <= 0.f || Seen.Contains(Start))
			{
				continue;
			}
			TArray<int32>& Chain = Runs.AddDefaulted_GetRef();
			TArray<int32> Pending = { Start };
			Seen.Add(Start);
			while (!Pending.IsEmpty())
			{
				const int32 Knot = Pending.Pop();
				Chain.Add(Knot);
				for (int32 PinIndex : G.Snapshot.Nodes[Knot].Pins)
				{
					for (int32 Linked : G.Snapshot.Pins[PinIndex].LinkedTo)
					{
						const int32 Owner = G.Snapshot.Pins[Linked].OwnerNode;
						if (G.Snapshot.Nodes[Owner].Kind == EFormatNodeKind::Knot && !Seen.Contains(Owner))
						{
							Seen.Add(Owner);
							Pending.Add(Owner);
						}
					}
				}
			}
		}
		return Runs;
	}

	/**
	 * Reroutes overlap neither each other nor a node, and a run spans at most MaxSpanNodes real nodes,
	 * not counting the source and consumers the wire joins itself.
	 */
	void CheckReroutes(FAutomationTestBase& Test, const TCHAR* Label, const FSyntheticGraphBuilder& G, int32 MaxSpanNodes)
	{
		auto Overlaps = [](const FSlateRect& A, const FSlateRect& B)
		{
			return A.Left < B.Right && B.Left < A.Right && A.Top < B.Bottom && B.Top < A.Bottom;
		};
		const TArray<TArray<int32>> Runs = RerouteRuns(G);
		for (int32 RunIndex = 0; RunIndex < Runs.Num(); ++RunIndex)
		{
			const TArray<int32>& Chain = Runs[RunIndex];
			for (int32 i = 0; i < Chain.Num(); ++i)
			{
				for (int32 j = i + 1; j < Chain.Num(); ++j)
				{
					Test.TestFalse(*FString::Printf(TEXT("%s: reroutes of run %d do not overlap"), Label, RunIndex), Overlaps(G.RectOf(Chain[i]), G.RectOf(Chain[j])));
				}
				for (int32 j = RunIndex + 1; j < Runs.Num(); ++j)
				{
					for (int32 Other : Runs[j])
					{
						Test.TestFalse(*FString::Printf(TEXT("%s: reroutes of runs %d and %d do not overlap"), Label, RunIndex, j), Overlaps(G.RectOf(Chain[i]), G.RectOf(Other)));
					}
				}
				for (int32 NodeIndex = 0; NodeIndex < G.Snapshot.Nodes.Num(); ++NodeIndex)
				{
					if (IsRealNode(G.Snapshot.Nodes[NodeIndex]))
					{
						Test.TestFalse(*FString::Printf(TEXT("%s: a reroute of run %d does not sit on '%s'"), Label, RunIndex, *G.Snapshot.Nodes[NodeIndex].DebugTitle),
							Overlaps(G.RectOf(Chain[i]), G.RectOf(NodeIndex)));
					}
				}
			}

			// The run's columns and the rows between its reroutes and the pins they join.
			float Left = TNumericLimits<float>::Max();
			float Right = -TNumericLimits<float>::Max();
			float Top = TNumericLimits<float>::Max();
			float Bottom = -TNumericLimits<float>::Max();
			TSet<int32> Joined;
			for (int32 Knot : Chain)
			{
				const FVector2f Center = G.PinPos(G.Snapshot.Nodes[Knot].Pins[0]);
				Left = FMath::Min(Left, Center.X);
				Right = FMath::Max(Right, Center.X);
				Top = FMath::Min(Top, Center.Y);
				Bottom = FMath::Max(Bottom, Center.Y);
				for (int32 PinIndex : G.Snapshot.Nodes[Knot].Pins)
				{
					for (int32 Linked : G.Snapshot.Pins[PinIndex].LinkedTo)
					{
						const int32 Owner = G.Snapshot.Pins[Linked].OwnerNode;
						if (G.Snapshot.Nodes[Owner].Kind != EFormatNodeKind::Knot)
						{
							Joined.Add(Owner);
							Top = FMath::Min(Top, G.PinPos(Linked).Y);
							Bottom = FMath::Max(Bottom, G.PinPos(Linked).Y);
							// The source's other consumers are joined by the same net; the wire does not pass them.
							for (int32 Sibling : G.Snapshot.Pins[Linked].LinkedTo)
							{
								Joined.Add(G.Snapshot.Pins[Sibling].OwnerNode);
							}
						}
					}
				}
			}
			int32 Spanned = 0;
			FString SpannedNames;
			if (Right - Left > 0.5f)
			{
				for (int32 NodeIndex = 0; NodeIndex < G.Snapshot.Nodes.Num(); ++NodeIndex)
				{
					if (!IsRealNode(G.Snapshot.Nodes[NodeIndex]) || Joined.Contains(NodeIndex))
					{
						continue;
					}
					if (Overlaps(G.RectOf(NodeIndex), FSlateRect(Left, Top, Right, Bottom)))
					{
						++Spanned;
						SpannedNames += FString::Printf(TEXT(" '%s' %s"), *G.Snapshot.Nodes[NodeIndex].DebugTitle, *G.RectOf(NodeIndex).ToString());
					}
				}
			}
			Test.TestTrue(*FString::Printf(TEXT("%s: reroute run %d spans %d nodes, at most %d allowed:%s in %s"), Label, RunIndex, Spanned, MaxSpanNodes, *SpannedNames, *FSlateRect(Left, Top, Right, Bottom).ToString()), Spanned <= MaxSpanNodes);
		}
	}

	/** One press on the Secondary Text block, applied to a copy. */
	FSyntheticGraphBuilder FormattedSecondaryText(FSecondaryTextGraph& N, const FFormatParams& P, bool bSplitBoxes = false)
	{
		FSyntheticGraphBuilder G;
		BuildSecondaryTextGraph(G, N, bSplitBoxes);
		FSyntheticGraphBuilder Formatted;
		Formatted.Snapshot = Applied(G.Snapshot, Run(G, P));
		return Formatted;
	}

	/**
	 * Three presses with the reroutes the editor spawns: 16 by 16, not the 42 by 24 estimate.
	 * Rounds two and three must be empty.
	 */
	void CheckStableRoundsMeasuredReroutes(FAutomationTestBase& Test, const TCHAR* Label, const FSyntheticGraphBuilder& Start, const FFormatParams& P, bool bMeasuredFromStart)
	{
		const FVector2f MeasuredSize(16.f, 16.f);
		FSyntheticGraphBuilder Round;
		Round.Snapshot = Start.Snapshot;
		if (!bMeasuredFromStart)
		{
			Round.Snapshot.KnotSize = FHeuristicGeometry::KnotSize;
			Round.Snapshot.KnotPinOffset = FHeuristicGeometry::KnotPinOffset(false);
		}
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
			const int32 FirstSpawned = Round.Snapshot.Nodes.Num();
			Round.Snapshot = Applied(Round.Snapshot, Result);
			for (int32 NodeIndex = FirstSpawned; NodeIndex < Round.Snapshot.Nodes.Num(); ++NodeIndex)
			{
				FFormatNode& Knot = Round.Snapshot.Nodes[NodeIndex];
				Knot.Size = MeasuredSize;
				for (int32 PinIndex : Knot.Pins)
				{
					Round.Snapshot.Pins[PinIndex].Offset = MeasuredSize * 0.5f;
				}
			}
			// The reroute size in the snapshot stays as measured before the first press, so the plan never changes.
			// Only the spawned widgets differ from the estimate.
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterSequenceExecWiresClearTest, "Editor.BlueprintGraphFormatter.SequenceExecWiresDoNotCross", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterSequenceExecWiresClearTest::RunTest(const FString& Parameters)
{
	// Each Then output must lead to a chain below the one before it,
	// and no exec wire may cross another exec wire or a node.
	FSecondaryTextGraph N;
	const FSyntheticGraphBuilder Formatted = FormattedSecondaryText(N, TestParams());

	const int32 FirstThen = Formatted.FindPin(N.Sequence, true, true, 0);
	const int32 SecondThen = Formatted.FindPin(N.Sequence, true, true, 1);
	const int32 ThirdThen = Formatted.FindPin(N.Sequence, true, true, 2);
	TestTrue(TEXT("Then 0 leads to a chain above Then 1"), Formatted.PinPos(Formatted.FindPin(N.IsValid, false, true, 0)).Y < Formatted.PinPos(Formatted.FindPin(N.Get, false, true, 0)).Y);
	TestTrue(TEXT("Then 1 leads to a chain above Then 2"), Formatted.PinPos(Formatted.FindPin(N.Get, false, true, 0)).Y < Formatted.PinPos(Formatted.FindPin(N.Branch, false, true, 0)).Y);
	TestTrue(TEXT("the Then pins sit top to bottom"), Formatted.PinPos(FirstThen).Y < Formatted.PinPos(SecondThen).Y && Formatted.PinPos(SecondThen).Y < Formatted.PinPos(ThirdThen).Y);

	const TArray<FWireSegment> Wires = WireSegments(Formatted);
	int32 Crossings = 0;
	for (int32 i = 0; i < Wires.Num(); ++i)
	{
		for (int32 j = i + 1; j < Wires.Num(); ++j)
		{
			if (Wires[i].bExec && Wires[j].bExec && WiresCross(Wires[i], Wires[j]))
			{
				++Crossings;
				AddError(FString::Printf(TEXT("exec wire into '%s' crosses exec wire into '%s'"), *Formatted.Snapshot.Nodes[Formatted.Snapshot.Pins[Wires[i].ToPin].OwnerNode].DebugTitle,
					*Formatted.Snapshot.Nodes[Formatted.Snapshot.Pins[Wires[j].ToPin].OwnerNode].DebugTitle));
			}
		}
	}
	TestEqual(TEXT("no exec wire crosses another exec wire"), Crossings, 0);
	TestEqual(TEXT("no exec wire runs behind a node"), CountWiresThroughNodes(*this, TEXT("Secondary Text"), Formatted, true), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterSequenceDataWiresShortestTest, "Editor.BlueprintGraphFormatter.SequenceDataWiresTakeShortestPath", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterSequenceDataWiresShortestTest::RunTest(const FString& Parameters)
{
	// Shared Tokens must reach Header Font at Size Of without a wire behind a node,
	// each input wire running left to right inside the band between its source row and input row.
	FSecondaryTextGraph N;
	const FSyntheticGraphBuilder Formatted = FormattedSecondaryText(N, TestParams());
	TestEqual(TEXT("every input wire is a shortest straight path"), CountDataWiresNotShortest(*this, TEXT("Secondary Text"), Formatted), 0);

	// Text Transform Policy Override sits beside Set Transform Policy, left of it and about level with its pin.
	const FSlateRect GetterRect = Formatted.RectOf(N.PolicyGetter);
	const FSlateRect ConsumerRect = Formatted.RectOf(N.SetTransform);
	const float GetterY = Formatted.PinPos(Formatted.FindDataPin(N.PolicyGetter, true, 0)).Y;
	const float PolicyPinY = Formatted.PinPos(Formatted.FindDataPin(N.SetTransform, false, 1)).Y;
	TestTrue(TEXT("the policy getter sits left of Set Transform Policy"), GetterRect.Right <= ConsumerRect.Left);
	TestTrue(TEXT("the policy getter sits within a row of the Set Transform Policy pin"), FMath::Abs(GetterY - PolicyPinY) <= 64.f);

	// The multiplier chain sits between the two exec rows it feeds, so its wires meet both pins without crossing.
	const float RowA = Formatted.PinPos(Formatted.FindPin(N.MobileA, false, true, 0)).Y;
	const float RowB = Formatted.PinPos(Formatted.FindPin(N.MobileB, false, true, 0)).Y;
	const float ChainY = Formatted.PinPos(Formatted.FindDataPin(N.MultiplierSelect, true, 0)).Y;
	TestTrue(TEXT("the first Set Mobile Font Size Multiplier row is above the second"), RowA < RowB);
	TestTrue(TEXT("the multiplier chain output sits between the two rows"), ChainY > RowA && ChainY < RowB);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterSequenceDataWiresClearTest, "Editor.BlueprintGraphFormatter.SequenceDataWiresAvoidUnrelatedNodes", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterSequenceDataWiresClearTest::RunTest(const FString& Parameters)
{
	// No data wire passes behind a node it is not connected to.
	FSecondaryTextGraph N;
	const FSyntheticGraphBuilder Formatted = FormattedSecondaryText(N, TestParams());
	TestEqual(TEXT("no data wire runs behind a node"), CountWiresThroughNodes(*this, TEXT("Secondary Text"), Formatted, false), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterSequenceRerouteRunsTest, "Editor.BlueprintGraphFormatter.SequenceRerouteRunsStayShort", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterSequenceRerouteRunsTest::RunTest(const FString& Parameters)
{
	// Reroutes do not overlap, and a run of them spans at most two nodes horizontally.
	FSecondaryTextGraph N;
	const FSyntheticGraphBuilder Formatted = FormattedSecondaryText(N, TestParams());
	CheckReroutes(*this, TEXT("Secondary Text"), Formatted, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterSequenceIdempotenceTest, "Editor.BlueprintGraphFormatter.SequenceGraphSecondPressChangesNothing", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterSequenceIdempotenceTest::RunTest(const FString& Parameters)
{
	for (int32 Mode = 0; Mode < 2; ++Mode)
	{
		FFormatParams P = TestParams();
		P.bStackedInputs = Mode == 1;
		FSyntheticGraphBuilder G;
		FSecondaryTextGraph N;
		BuildSecondaryTextGraph(G, N);
		const FLayoutResult First = Run(G, P);
		TestTrue(TEXT("first press changed something"), !First.IsEmpty());

		FSyntheticGraphBuilder Second;
		Second.Snapshot = Applied(G.Snapshot, First);
		const FLayoutResult Again = Run(Second, P);
		TestEqual(FString::Printf(TEXT("second press moves nothing (mode %d): positions"), Mode), Again.NewPositions.Num(), 0);
		TestEqual(FString::Printf(TEXT("second press moves nothing (mode %d): comments"), Mode), Again.NewCommentBounds.Num(), 0);
		TestEqual(FString::Printf(TEXT("second press moves nothing (mode %d): new reroutes"), Mode), CountKnots(Again), 0);
		TestEqual(FString::Printf(TEXT("second press moves nothing (mode %d): merge reroutes"), Mode), Again.NewMergeKnots.Num(), 0);
		TestEqual(FString::Printf(TEXT("second press moves nothing (mode %d): removed reroutes"), Mode), Again.KnotsToRemove.Num(), 0);
		TestTrue(FString::Printf(TEXT("second press is empty (mode %d)"), Mode), Again.IsEmpty());
		for (const TPair<int32, FVector2f>& Moved : Again.NewPositions)
		{
			AddInfo(FString::Printf(TEXT("moved again: %s from %s to %s"), *Second.Snapshot.Nodes[Moved.Key].DebugTitle,
				*Second.Snapshot.Nodes[Moved.Key].Pos.ToString(), *Moved.Value.ToString()));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterSequenceMeasuredRoundsTest, "Editor.BlueprintGraphFormatter.SequenceGraphRoundsWithMeasuredReroutes", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterSequenceMeasuredRoundsTest::RunTest(const FString& Parameters)
{
	// Press three times with 16 by 16 reroutes, as the editor does, not the estimate the plan used.
	for (int32 Stacked = 0; Stacked < 2; ++Stacked)
	{
		FFormatParams P = TestParams();
		P.bStackedInputs = Stacked == 1;
		const FString Mode = Stacked == 1 ? TEXT(" (stacked)") : TEXT(" (expanded)");
		FSyntheticGraphBuilder G;
		FSecondaryTextGraph N;
		BuildSecondaryTextGraph(G, N);
		CheckStableRoundsMeasuredReroutes(*this, *(TEXT("Secondary Text, reroutes measured from the start") + Mode), G, P, true);
		CheckStableRoundsMeasuredReroutes(*this, *(TEXT("Secondary Text, reroutes measured after the first press") + Mode), G, P, false);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterSequenceBoxesClearTest, "Editor.BlueprintGraphFormatter.SequenceChainBoxesDoNotOverlap", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterSequenceBoxesClearTest::RunTest(const FString& Parameters)
{
	// The Add support and Secondary Text boxes must not overlap and no node may sit in the second box's title.
	// The Select under Header Font also feeds a Set Font, so the later chain has to clear its tree and box.
	for (int32 Stacked = 0; Stacked < 2; ++Stacked)
	{
		FFormatParams P = TestParams();
		P.bStackedInputs = Stacked == 1;
		const FString Mode = Stacked == 1 ? TEXT(" (stacked)") : TEXT(" (expanded)");
		FSecondaryTextGraph N;
		FSyntheticGraphBuilder G;
		BuildSecondaryTextGraph(G, N, true);
		FSyntheticGraphBuilder Formatted;
		Formatted.Snapshot = Applied(G.Snapshot, Run(G, P));

		const FSlateRect First = Formatted.RectOf(N.AddSupportBox);
		const FSlateRect Second = Formatted.RectOf(N.SecondaryBox);
		const bool bOverlap = First.Left < Second.Right && Second.Left < First.Right && First.Top < Second.Bottom && Second.Top < First.Bottom;
		TestFalse(*FString::Printf(TEXT("the Add support box %s and the Secondary Text box %s do not overlap%s"), *First.ToString(), *Second.ToString(), *Mode), bOverlap);
		const FSlateRect Literal = Formatted.RectOf(N.HeaderLiteral);
		TestTrue(*(TEXT("the enum literal stays inside the Add support box") + Mode), Literal.Left >= First.Left && Literal.Right <= First.Right && Literal.Top >= First.Top && Literal.Bottom <= First.Bottom);
		TestTrue(*(TEXT("the Secondary Text box sits below the Add support box") + Mode), Second.Top >= First.Bottom);

		FSyntheticGraphBuilder Again;
		Again.Snapshot = Formatted.Snapshot;
		TestTrue(*(TEXT("a second press is empty") + Mode), Run(Again, P).IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterSequenceSecondConsumerGetterTest, "Editor.BlueprintGraphFormatter.GetterWithSecondConsumerStaysBesideNearestConsumer", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterSequenceSecondConsumerGetterTest::RunTest(const FString& Parameters)
{
	// The policy getter also feeds a Not Equal (Enum) that decides the Branch; it sits beside that consumer,
	// every wire clear of other nodes and no run of reroutes longer than the span cap.
	FSecondaryTextGraph N;
	const FSyntheticGraphBuilder Formatted = FormattedSecondaryText(N, TestParams(), true);
	const FSlateRect Getter = Formatted.RectOf(N.PolicyGetter);
	const FSlateRect Compare = Formatted.RectOf(N.PolicyCompare);
	TestTrue(TEXT("the policy getter sits left of the Not Equal"), Getter.Right <= Compare.Left);
	TestTrue(TEXT("the policy getter sits beside the Not Equal, one input gap away"), Compare.Left - Getter.Right <= 2.f * TestParams().InputGapX);
	TestTrue(TEXT("the Not Equal sits left of the Branch"), Compare.Right <= Formatted.RectOf(N.Branch).Left);
	TestEqual(TEXT("no data wire runs behind a node"), CountWiresThroughNodes(*this, TEXT("Second consumer"), Formatted, false), 0);
	CheckReroutes(*this, TEXT("Second consumer"), Formatted, 2);
	return true;
}


namespace
{
	/** Node sizes, pin offsets and wires of the recreated graph, as the editor measured them before the first press. */

	struct FRecNode { EFormatNodeKind Kind; float X, Y, W, H; const TCHAR* Title; };

	struct FRecPin { int32 Owner; bool bOut; bool bExec; bool bHidden; int32 Order; float OX, OY; };

	constexpr FRecNode RecNodes[] =
	{

		{ EFormatNodeKind::Entry, 102.f, 255.f, 140.f, 77.f, TEXT("UpdateFonts") },

		{ EFormatNodeKind::Exec, 323.f, 255.f, 135.f, 156.f, TEXT("Sequence") },

		{ EFormatNodeKind::Exec, 969.f, 255.f, 225.f, 94.f, TEXT("Is Valid") },

		{ EFormatNodeKind::Exec, 969.f, 476.f, 225.f, 94.f, TEXT("Is Valid") },

		{ EFormatNodeKind::Exec, 2981.f, 238.f, 234.f, 137.f, TEXT("Set Font") },

		{ EFormatNodeKind::Exec, 2981.f, 516.f, 234.f, 137.f, TEXT("Set Font") },

		{ EFormatNodeKind::Exec, 1866.f, 459.f, 234.f, 137.f, TEXT("Set Font") },

		{ EFormatNodeKind::Exec, 4879.f, 238.f, 240.f, 137.f, TEXT("Set Mobile Font Size Multiplier") },

		{ EFormatNodeKind::Exec, 4879.f, 516.f, 240.f, 137.f, TEXT("Set Mobile Font Size Multiplier") },

		{ EFormatNodeKind::Exec, 2203.f, 459.f, 240.f, 137.f, TEXT("Set Mobile Font Size Multiplier") },

		{ EFormatNodeKind::Exec, 969.f, 1139.f, 180.f, 94.f, TEXT("Branch") },

		{ EFormatNodeKind::Exec, 1547.f, 1115.f, 234.f, 137.f, TEXT("Set Transform Policy") },

		{ EFormatNodeKind::Pure, 2618.f, 374.f, 251.f, 90.f, TEXT("Header Font at Size Of") },

		{ EFormatNodeKind::Pure, 754.f, 333.f, 136.f, 38.f, TEXT("Get Shared Tokens") },

		{ EFormatNodeKind::Pure, 782.f, 629.f, 172.f, 38.f, TEXT("Get Block Secondary Text") },

		{ EFormatNodeKind::Pure, 1224.f, 397.f, 132.f, 38.f, TEXT("Get Text") },

		{ EFormatNodeKind::Pure, 1244.f, 414.f, 132.f, 38.f, TEXT("Get Text") },

		{ EFormatNodeKind::Pure, 1264.f, 431.f, 132.f, 38.f, TEXT("Get Text") },

		{ EFormatNodeKind::Pure, 1285.f, 448.f, 132.f, 38.f, TEXT("Get Text") },

		{ EFormatNodeKind::Pure, 1305.f, 465.f, 132.f, 38.f, TEXT("Get Text") },

		{ EFormatNodeKind::Pure, 1326.f, 482.f, 132.f, 38.f, TEXT("Get Text") },

		{ EFormatNodeKind::Pure, 1608.f, 544.f, 172.f, 38.f, TEXT("Get Block Secondary Text") },

		{ EFormatNodeKind::Pure, 1309.f, 622.f, 175.f, 38.f, TEXT("Get Large Secondary Font") },

		{ EFormatNodeKind::Pure, 1285.f, 700.f, 187.f, 38.f, TEXT("Get Medium Secondary Font") },

		{ EFormatNodeKind::Pure, 1309.f, 778.f, 174.f, 38.f, TEXT("Get Small Secondary Font") },

		{ EFormatNodeKind::Pure, 1343.f, 856.f, 132.f, 38.f, TEXT("Get ButtonSize") },

		{ EFormatNodeKind::Pure, 1564.f, 595.f, 201.f, 150.f, TEXT("Select") },

		{ EFormatNodeKind::Pure, 1030.f, 1336.f, 292.f, 38.f, TEXT("Get Mobile Font Size Multiplier Secondary Large") },

		{ EFormatNodeKind::Pure, 1030.f, 1414.f, 291.f, 38.f, TEXT("Get Mobile Font Size Multiplier Secondary Small") },

		{ EFormatNodeKind::Pure, 1030.f, 1496.f, 132.f, 38.f, TEXT("Get ButtonSize") },

		{ EFormatNodeKind::Pure, 1448.f, 1326.f, 206.f, 150.f, TEXT("Select") },

		{ EFormatNodeKind::Pure, 1455.f, 1553.f, 305.f, 38.f, TEXT("Get Mobile Font Size Multiplier Secondary Override") },

		{ EFormatNodeKind::Pure, 1455.f, 1635.f, 287.f, 38.f, TEXT("Get Override Default Mobile Font Size Multiplier") },

		{ EFormatNodeKind::Pure, 1890.f, 1326.f, 209.f, 120.f, TEXT("Select") },

		{ EFormatNodeKind::Pure, 1785.f, 1723.f, 159.f, 38.f, TEXT("Get Small Primary Font") },

		{ EFormatNodeKind::Pure, 1785.f, 1802.f, 172.f, 38.f, TEXT("Get Medium Primary Font") },

		{ EFormatNodeKind::Pure, 2023.f, 1689.f, 204.f, 120.f, TEXT("Select") },

		{ EFormatNodeKind::Pure, 2329.f, 1689.f, 204.f, 120.f, TEXT("Select") },

		{ EFormatNodeKind::Pure, 1564.f, 1910.f, 132.f, 38.f, TEXT("Get ButtonSize") },

		{ EFormatNodeKind::Pure, 1710.f, 1910.f, 148.f, 60.f, TEXT("Equal (Enum)") },

		{ EFormatNodeKind::Pure, 1292.f, 1972.f, 363.f, 88.f, TEXT("Literal enum E_UI_ButtonSize") },

		{ EFormatNodeKind::Pure, 2091.f, 2135.f, 160.f, 38.f, TEXT("Get Large Primary Font") },

		{ EFormatNodeKind::Pure, 1863.f, 2233.f, 132.f, 38.f, TEXT("Get ButtonSize") },

		{ EFormatNodeKind::Pure, 2074.f, 2220.f, 148.f, 60.f, TEXT("Equal (Enum)") },

		{ EFormatNodeKind::Pure, 1587.f, 2298.f, 363.f, 88.f, TEXT("Literal enum E_UI_ButtonSize") },

		{ EFormatNodeKind::Pure, 3638.f, 765.f, 231.f, 38.f, TEXT("Get Mobile Font Size Multiplier Small") },

		{ EFormatNodeKind::Pure, 3638.f, 836.f, 244.f, 38.f, TEXT("Get Mobile Font Size Multiplier Medium") },

		{ EFormatNodeKind::Pure, 3984.f, 720.f, 209.f, 120.f, TEXT("Select") },

		{ EFormatNodeKind::Pure, 4284.f, 720.f, 209.f, 120.f, TEXT("Select") },

		{ EFormatNodeKind::Pure, 4579.f, 720.f, 209.f, 120.f, TEXT("Select") },

		{ EFormatNodeKind::Pure, 3587.f, 931.f, 132.f, 38.f, TEXT("Get ButtonSize") },

		{ EFormatNodeKind::Pure, 3740.f, 911.f, 148.f, 60.f, TEXT("Equal (Enum)") },

		{ EFormatNodeKind::Pure, 3247.f, 1009.f, 363.f, 88.f, TEXT("Literal enum E_UI_ButtonSize") },

		{ EFormatNodeKind::Pure, 3944.f, 1156.f, 232.f, 38.f, TEXT("Get Mobile Font Size Multiplier Large") },

		{ EFormatNodeKind::Pure, 3825.f, 1258.f, 132.f, 38.f, TEXT("Get ButtonSize") },

		{ EFormatNodeKind::Pure, 4046.f, 1241.f, 148.f, 60.f, TEXT("Equal (Enum)") },

		{ EFormatNodeKind::Pure, 3536.f, 1326.f, 363.f, 88.f, TEXT("Literal enum E_UI_ButtonSize") },

		{ EFormatNodeKind::Pure, 4226.f, 1479.f, 245.f, 38.f, TEXT("Get Mobile Font Size Multiplier Override") },

		{ EFormatNodeKind::Pure, 4182.f, 1553.f, 287.f, 38.f, TEXT("Get Override Default Mobile Font Size Multiplier") },

		{ EFormatNodeKind::Pure, 584.f, 1217.f, 263.f, 38.f, TEXT("Get Override Default Text Transform Policy") },

		{ EFormatNodeKind::Pure, 1224.f, 2448.f, 221.f, 38.f, TEXT("Get Text Transform Policy Override") },

		{ EFormatNodeKind::Comment, 534.f, 188.f, 4764.f, 2358.f, TEXT("Secondary Text") },

	};

	constexpr FRecPin RecPins[] =
	{

		{ 0, true, false, false, 0, 140.f, 19.5f },

		{ 0, true, true, false, 1, 140.f, 58.f },

		{ 1, false, true, false, 0, 0.f, 43.f },

		{ 1, true, true, false, 0, 135.f, 43.f },

		{ 1, true, true, false, 1, 135.f, 75.f },

		{ 1, true, true, false, 2, 135.f, 107.f },

		{ 2, false, true, false, 0, 0.f, 43.f },

		{ 2, false, false, false, 1, 0.f, 74.f },

		{ 2, true, true, false, 0, 225.f, 43.f },

		{ 2, true, true, false, 1, 225.f, 75.f },

		{ 3, false, true, false, 0, 0.f, 43.f },

		{ 3, false, false, false, 1, 0.f, 74.f },

		{ 3, true, true, false, 0, 225.f, 43.f },

		{ 3, true, true, false, 1, 225.f, 75.f },

		{ 4, false, true, false, 0, 0.f, 58.f },

		{ 4, true, true, false, 0, 234.f, 58.f },

		{ 4, false, false, false, 1, 0.f, 89.f },

		{ 4, false, false, false, 2, 0.f, 119.f },

		{ 5, false, true, false, 0, 0.f, 58.f },

		{ 5, true, true, false, 0, 234.f, 58.f },

		{ 5, false, false, false, 1, 0.f, 89.f },

		{ 5, false, false, false, 2, 0.f, 119.f },

		{ 6, false, true, false, 0, 0.f, 58.f },

		{ 6, true, true, false, 0, 234.f, 58.f },

		{ 6, false, false, false, 1, 0.f, 89.f },

		{ 6, false, false, false, 2, 0.f, 119.f },

		{ 7, false, true, false, 0, 0.f, 58.f },

		{ 7, true, true, false, 0, 240.f, 58.f },

		{ 7, false, false, false, 1, 0.f, 89.f },

		{ 7, false, false, false, 2, 0.f, 119.f },

		{ 8, false, true, false, 0, 0.f, 58.f },

		{ 8, true, true, false, 0, 240.f, 58.f },

		{ 8, false, false, false, 1, 0.f, 89.f },

		{ 8, false, false, false, 2, 0.f, 119.f },

		{ 9, false, true, false, 0, 0.f, 58.f },

		{ 9, true, true, false, 0, 240.f, 58.f },

		{ 9, false, false, false, 1, 0.f, 89.f },

		{ 9, false, false, false, 2, 0.f, 119.f },

		{ 10, false, true, false, 0, 0.f, 43.f },

		{ 10, false, false, false, 1, 0.f, 74.f },

		{ 10, true, true, false, 0, 180.f, 43.f },

		{ 10, true, true, false, 1, 180.f, 75.f },

		{ 11, false, true, false, 0, 0.f, 58.f },

		{ 11, true, true, false, 0, 234.f, 58.f },

		{ 11, false, false, false, 1, 0.f, 89.f },

		{ 11, false, false, false, 2, 0.f, 119.f },

		{ 12, false, false, true, 0, 0.f, 44.f },

		{ 12, false, false, false, 0, 0.f, 42.f },

		{ 12, false, false, false, 1, 0.f, 72.f },

		{ 12, true, false, false, 0, 251.f, 42.f },

		{ 13, true, false, false, 0, 136.f, 19.f },

		{ 13, false, false, true, 0, 0.f, 19.f },

		{ 14, true, false, false, 0, 172.f, 19.f },

		{ 14, false, false, true, 0, 0.f, 19.f },

		{ 15, true, false, false, 0, 132.f, 19.f },

		{ 15, false, false, true, 0, 0.f, 19.f },

		{ 16, true, false, false, 0, 132.f, 19.f },

		{ 16, false, false, true, 0, 0.f, 19.f },

		{ 17, true, false, false, 0, 132.f, 19.f },

		{ 17, false, false, true, 0, 0.f, 19.f },

		{ 18, true, false, false, 0, 132.f, 19.f },

		{ 18, false, false, true, 0, 0.f, 19.f },

		{ 19, true, false, false, 0, 132.f, 19.f },

		{ 19, false, false, true, 0, 0.f, 19.f },

		{ 20, true, false, false, 0, 132.f, 19.f },

		{ 20, false, false, true, 0, 0.f, 19.f },

		{ 21, true, false, false, 0, 172.f, 19.f },

		{ 21, false, false, true, 0, 0.f, 19.f },

		{ 22, true, false, false, 0, 175.f, 19.f },

		{ 22, false, false, true, 0, 0.f, 19.f },

		{ 23, true, false, false, 0, 187.f, 19.f },

		{ 23, false, false, true, 0, 0.f, 19.f },

		{ 24, true, false, false, 0, 174.f, 19.f },

		{ 24, false, false, true, 0, 0.f, 19.f },

		{ 25, true, false, false, 0, 132.f, 19.f },

		{ 25, false, false, true, 0, 0.f, 19.f },

		{ 26, false, false, false, 0, 0.f, 42.f },

		{ 26, false, false, false, 1, 0.f, 72.f },

		{ 26, false, false, false, 2, 0.f, 102.f },

		{ 26, false, false, false, 3, 0.f, 132.f },

		{ 26, true, false, false, 0, 201.f, 42.f },

		{ 27, true, false, false, 0, 292.f, 19.f },

		{ 27, false, false, true, 0, 0.f, 19.f },

		{ 28, true, false, false, 0, 291.f, 19.f },

		{ 28, false, false, true, 0, 0.f, 19.f },

		{ 29, true, false, false, 0, 132.f, 19.f },

		{ 29, false, false, true, 0, 0.f, 19.f },

		{ 30, false, false, false, 0, 0.f, 42.f },

		{ 30, false, false, false, 1, 0.f, 72.f },

		{ 30, false, false, false, 2, 0.f, 102.f },

		{ 30, false, false, false, 3, 0.f, 132.f },

		{ 30, true, false, false, 0, 206.f, 42.f },

		{ 31, true, false, false, 0, 305.f, 19.f },

		{ 31, false, false, true, 0, 0.f, 19.f },

		{ 32, true, false, false, 0, 287.f, 19.f },

		{ 32, false, false, true, 0, 0.f, 19.f },

		{ 33, false, false, false, 0, 0.f, 42.f },

		{ 33, false, false, false, 1, 0.f, 72.f },

		{ 33, false, false, false, 2, 0.f, 102.f },

		{ 33, true, false, false, 0, 209.f, 42.f },

		{ 34, true, false, false, 0, 159.f, 19.f },

		{ 34, false, false, true, 0, 0.f, 19.f },

		{ 35, true, false, false, 0, 172.f, 19.f },

		{ 35, false, false, true, 0, 0.f, 19.f },

		{ 36, false, false, false, 0, 0.f, 42.f },

		{ 36, false, false, false, 1, 0.f, 72.f },

		{ 36, false, false, false, 2, 0.f, 102.f },

		{ 36, true, false, false, 0, 204.f, 42.f },

		{ 37, false, false, false, 0, 0.f, 42.f },

		{ 37, false, false, false, 1, 0.f, 72.f },

		{ 37, false, false, false, 2, 0.f, 102.f },

		{ 37, true, false, false, 0, 204.f, 42.f },

		{ 38, true, false, false, 0, 132.f, 19.f },

		{ 38, false, false, true, 0, 0.f, 19.f },

		{ 39, true, false, false, 0, 148.f, 30.f },

		{ 39, false, false, false, 0, 0.f, 16.5f },

		{ 39, false, false, false, 1, 0.f, 43.5f },

		{ 40, false, false, false, 0, 0.f, 56.f },

		{ 40, true, false, false, 0, 363.f, 42.f },

		{ 41, true, false, false, 0, 160.f, 19.f },

		{ 41, false, false, true, 0, 0.f, 19.f },

		{ 42, true, false, false, 0, 132.f, 19.f },

		{ 42, false, false, true, 0, 0.f, 19.f },

		{ 43, true, false, false, 0, 148.f, 30.f },

		{ 43, false, false, false, 0, 0.f, 16.5f },

		{ 43, false, false, false, 1, 0.f, 43.5f },

		{ 44, false, false, false, 0, 0.f, 56.f },

		{ 44, true, false, false, 0, 363.f, 42.f },

		{ 45, true, false, false, 0, 231.f, 19.f },

		{ 45, false, false, true, 0, 0.f, 19.f },

		{ 46, true, false, false, 0, 244.f, 19.f },

		{ 46, false, false, true, 0, 0.f, 19.f },

		{ 47, false, false, false, 0, 0.f, 42.f },

		{ 47, false, false, false, 1, 0.f, 72.f },

		{ 47, false, false, false, 2, 0.f, 102.f },

		{ 47, true, false, false, 0, 209.f, 42.f },

		{ 48, false, false, false, 0, 0.f, 42.f },

		{ 48, false, false, false, 1, 0.f, 72.f },

		{ 48, false, false, false, 2, 0.f, 102.f },

		{ 48, true, false, false, 0, 209.f, 42.f },

		{ 49, false, false, false, 0, 0.f, 42.f },

		{ 49, false, false, false, 1, 0.f, 72.f },

		{ 49, false, false, false, 2, 0.f, 102.f },

		{ 49, true, false, false, 0, 209.f, 42.f },

		{ 50, true, false, false, 0, 132.f, 19.f },

		{ 50, false, false, true, 0, 0.f, 19.f },

		{ 51, true, false, false, 0, 148.f, 30.f },

		{ 51, false, false, false, 0, 0.f, 16.5f },

		{ 51, false, false, false, 1, 0.f, 43.5f },

		{ 52, false, false, false, 0, 0.f, 56.f },

		{ 52, true, false, false, 0, 363.f, 42.f },

		{ 53, true, false, false, 0, 232.f, 19.f },

		{ 53, false, false, true, 0, 0.f, 19.f },

		{ 54, true, false, false, 0, 132.f, 19.f },

		{ 54, false, false, true, 0, 0.f, 19.f },

		{ 55, true, false, false, 0, 148.f, 30.f },

		{ 55, false, false, false, 0, 0.f, 16.5f },

		{ 55, false, false, false, 1, 0.f, 43.5f },

		{ 56, false, false, false, 0, 0.f, 56.f },

		{ 56, true, false, false, 0, 363.f, 42.f },

		{ 57, true, false, false, 0, 245.f, 19.f },

		{ 57, false, false, true, 0, 0.f, 19.f },

		{ 58, true, false, false, 0, 287.f, 19.f },

		{ 58, false, false, true, 0, 0.f, 19.f },

		{ 59, true, false, false, 0, 263.f, 19.f },

		{ 59, false, false, true, 0, 0.f, 19.f },

		{ 60, true, false, false, 0, 221.f, 19.f },

		{ 60, false, false, true, 0, 0.f, 19.f },

	};

	/** Output pin, input pin. */
	constexpr int32 RecLinks[][2] =
	{

		{ 1, 2 }, { 3, 6 }, { 4, 10 }, { 5, 38 }, { 8, 14 }, { 9, 18 }, { 12, 22 }, { 15, 26 },

		{ 19, 30 }, { 23, 34 }, { 40, 42 }, { 49, 17 }, { 50, 7 }, { 50, 47 }, { 52, 11 }, { 54, 16 },

		{ 56, 20 }, { 58, 28 }, { 60, 32 }, { 62, 36 }, { 64, 44 }, { 66, 24 }, { 68, 76 }, { 70, 77 },

		{ 72, 78 }, { 74, 79 }, { 80, 25 }, { 81, 87 }, { 83, 88 }, { 83, 89 }, { 85, 90 }, { 91, 96 },

		{ 92, 97 }, { 94, 98 }, { 99, 37 }, { 100, 104 }, { 102, 105 }, { 107, 108 }, { 111, 48 }, { 111, 21 },

		{ 112, 115 }, { 114, 106 }, { 118, 116 }, { 119, 109 }, { 121, 124 }, { 123, 110 }, { 127, 125 }, { 128, 132 },

		{ 130, 133 }, { 135, 136 }, { 139, 140 }, { 143, 29 }, { 143, 33 }, { 144, 147 }, { 146, 134 }, { 150, 148 },

		{ 151, 137 }, { 153, 156 }, { 155, 138 }, { 159, 157 }, { 160, 141 }, { 162, 142 }, { 164, 39 }, { 166, 45 },

	};

	constexpr int32 RecCommentNode = 61;

	constexpr float RecCommentTitleBar = 37.f;

	constexpr float RecCommentBubble = 38.f;

	constexpr float RecKnotSize[4] = { 42.f, 24.f, 21.f, 9.5f };


	/** Node indices of the recreated graph, named by what the checks read. */
	struct FRecreated
	{
		static constexpr int32 Sequence = 1;
		static constexpr int32 IsValidA = 2;
		static constexpr int32 IsValidB = 3;
		static constexpr int32 SetFontA = 4;
		static constexpr int32 SetFontB = 5;
		static constexpr int32 SetFontC = 6;
		static constexpr int32 MobileA = 7;
		static constexpr int32 MobileB = 8;
		static constexpr int32 MobileC = 9;
		static constexpr int32 Branch = 10;
		static constexpr int32 SetTransform = 11;
		static constexpr int32 HeaderFont = 12;
		static constexpr int32 SharedTokens = 13;
		static constexpr int32 FirstTextGetter = 15;
		static constexpr int32 LastTextGetter = 20;
		static constexpr int32 MultiplierSelect = 49;
		static constexpr int32 PolicyGetter = 60;
	};

	/** The graph rebuilt from the editor's own measurements: every node, pin offset and wire as the first press saw them. */
	void BuildRecreatedGraph(FSyntheticGraphBuilder& G)
	{
		G.Snapshot.KnotSize = FVector2f(RecKnotSize[0], RecKnotSize[1]);
		G.Snapshot.KnotPinOffset = FVector2f(RecKnotSize[2], RecKnotSize[3]);
		for (const FRecNode& Source : RecNodes)
		{
			G.AddNode(Source.Kind, FVector2f(Source.X, Source.Y), FVector2f(Source.W, Source.H), Source.Title);
		}
		G.Snapshot.Nodes[0].EventCategory = EEventCategory::Gameplay;
		for (const FRecPin& Source : RecPins)
		{
			FFormatPin Pin;
			Pin.OwnerNode = Source.Owner;
			Pin.bOutput = Source.bOut;
			Pin.bExec = Source.bExec;
			Pin.bHidden = Source.bHidden;
			Pin.OrderInDirection = Source.Order;
			Pin.Offset = FVector2f(Source.OX, Source.OY);
			G.Snapshot.Nodes[Source.Owner].Pins.Add(G.Snapshot.Pins.Add(Pin));
		}
		for (const int32 (&Link)[2] : RecLinks)
		{
			G.Link(Link[0], Link[1]);
		}
		FFormatNode& Box = G.Snapshot.Nodes[RecCommentNode];
		Box.TitleBarHeight = RecCommentTitleBar;
		Box.BubbleHeight = RecCommentBubble;
		for (int32 Node = 2; Node < RecCommentNode; ++Node)
		{
			Box.ContainedNodes.Add(Node);
		}
	}

	FSyntheticGraphBuilder FormattedRecreated(FLayoutResult& OutResult, const FFormatParams& P)
	{
		FSyntheticGraphBuilder G;
		BuildRecreatedGraph(G);
		OutResult = Run(G, P);
		FSyntheticGraphBuilder Formatted;
		Formatted.Snapshot = Applied(G.Snapshot, OutResult);
		return Formatted;
	}

	/** The curve the editor draws for a wire: a cubic Hermite spline with ComputeSplineTangent tangents. */
	TArray<FVector2f> DrawnSpline(const FVector2f& Start, const FVector2f& End)
	{
		const FVector2f Delta = End - Start;
		const bool bForward = Delta.X >= 0.f;
		const float Horizontal = FMath::Min(FMath::Abs(Delta.X), bForward ? 1000.f : 200.f);
		const float Vertical = FMath::Min(FMath::Abs(Delta.Y), bForward ? 1000.f : 200.f);
		const float Tangent = bForward ? Horizontal + Vertical : 2.f * Horizontal + 1.5f * Vertical;
		TArray<FVector2f> Points;
		constexpr int32 Steps = 48;
		for (int32 Step = 0; Step <= Steps; ++Step)
		{
			const float T = static_cast<float>(Step) / Steps;
			const float T2 = T * T;
			const float T3 = T2 * T;
			const float H00 = 2.f * T3 - 3.f * T2 + 1.f;
			const float H10 = T3 - 2.f * T2 + T;
			const float H01 = -2.f * T3 + 3.f * T2;
			const float H11 = T3 - T2;
			Points.Add(FVector2f(H00 * Start.X + H10 * Tangent + H01 * End.X + H11 * Tangent, H00 * Start.Y + H01 * End.Y));
		}
		return Points;
	}

	bool CurveThroughRect(const TArray<FVector2f>& Curve, const FSlateRect& Rect)
	{
		for (int32 i = 0; i + 1 < Curve.Num(); ++i)
		{
			if (SegmentThroughRect(Curve[i], Curve[i + 1], Rect))
			{
				return true;
			}
		}
		return false;
	}

	/** The node a wire really comes from: reroutes on the way are followed back to the pin that feeds them. */
	int32 SourceNodeOfWire(const FSyntheticGraphBuilder& G, int32 FromPin)
	{
		int32 Node = G.Snapshot.Pins[FromPin].OwnerNode;
		for (int32 Depth = 0; G.Snapshot.Nodes[Node].Kind == EFormatNodeKind::Knot && Depth < G.Snapshot.Nodes.Num(); ++Depth)
		{
			int32 Upstream = INDEX_NONE;
			for (int32 KnotPin : G.Snapshot.Nodes[Node].Pins)
			{
				if (!G.Snapshot.Pins[KnotPin].bOutput && !G.Snapshot.Pins[KnotPin].LinkedTo.IsEmpty())
				{
					Upstream = G.Snapshot.Pins[G.Snapshot.Pins[KnotPin].LinkedTo[0]].OwnerNode;
				}
			}
			if (Upstream == INDEX_NONE)
			{
				break;
			}
			Node = Upstream;
		}
		return Node;
	}

	/**
	 * Wires of one kind whose drawn curve runs behind a node they do not join; each is reported.
	 * A dip of Inset units into a node edge is a pin approach and does not count. With OnlyFrom, only that node's wires.
	 */
	int32 CountCurvesThroughNodes(FAutomationTestBase& Test, const TCHAR* Label, const FSyntheticGraphBuilder& G, bool bExec, float Inset, int32 OnlyFrom = INDEX_NONE)
	{
		int32 Count = 0;
		for (const FWireSegment& Wire : WireSegments(G))
		{
			if (Wire.bExec != bExec || (OnlyFrom != INDEX_NONE && SourceNodeOfWire(G, Wire.FromPin) != OnlyFrom))
			{
				continue;
			}
			const int32 FromOwner = G.Snapshot.Pins[Wire.FromPin].OwnerNode;
			const int32 ToOwner = G.Snapshot.Pins[Wire.ToPin].OwnerNode;
			const TArray<FVector2f> Curve = DrawnSpline(Wire.A, Wire.B);
			for (int32 NodeIndex = 0; NodeIndex < G.Snapshot.Nodes.Num(); ++NodeIndex)
			{
				if (NodeIndex == FromOwner || NodeIndex == ToOwner || !IsRealNode(G.Snapshot.Nodes[NodeIndex]))
				{
					continue;
				}
				const FSlateRect Rect = G.RectOf(NodeIndex);
				if (CurveThroughRect(Curve, FSlateRect(Rect.Left + Inset, Rect.Top + Inset, Rect.Right - Inset, Rect.Bottom - Inset)))
				{
					++Count;
					Test.AddError(FString::Printf(TEXT("%s: %s wire from '%s' (%s) to '%s' (%s) is drawn behind '%s' at %s"), Label, bExec ? TEXT("exec") : TEXT("data"),
						*G.Snapshot.Nodes[FromOwner].DebugTitle, *Wire.A.ToString(), *G.Snapshot.Nodes[ToOwner].DebugTitle, *Wire.B.ToString(), *G.Snapshot.Nodes[NodeIndex].DebugTitle, *Rect.ToString()));
				}
			}
		}
		return Count;
	}

	bool CurvesCross(const TArray<FVector2f>& P, const TArray<FVector2f>& Q)
	{
		for (int32 i = 0; i + 1 < P.Num(); ++i)
		{
			for (int32 j = 0; j + 1 < Q.Num(); ++j)
			{
				FWireSegment A;
				A.A = P[i];
				A.B = P[i + 1];
				FWireSegment B;
				B.A = Q[j];
				B.B = Q[j + 1];
				if (WiresCross(A, B))
				{
					return true;
				}
			}
		}
		return false;
	}

	/** The least distance between two drawn curves, measured from the points of each to the segments of the other. */
	float CurveClearance(const TArray<FVector2f>& P, const TArray<FVector2f>& Q)
	{
		float Least = TNumericLimits<float>::Max();
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const TArray<FVector2f>& Points = Side == 0 ? P : Q;
			const TArray<FVector2f>& Other = Side == 0 ? Q : P;
			for (const FVector2f& Point : Points)
			{
				for (int32 i = 0; i + 1 < Other.Num(); ++i)
				{
					const FVector2f Closest = FMath::ClosestPointOnSegment2D(Point, Other[i], Other[i + 1]);
					Least = FMath::Min(Least, FVector2f::Distance(Point, Closest));
				}
			}
		}
		return Least;
	}

	bool HasNote(const FLayoutResult& Result, const TCHAR* Fragment)
	{
		return Result.Notes.ContainsByPredicate([Fragment](const FString& Note) { return Note.Contains(Fragment); });
	}

	/** Where every real node and reroute ended up, for reading a failed check against the layout. */
	void ReportRecreatedLayout(FAutomationTestBase& Test, const FSyntheticGraphBuilder& G, const FLayoutResult& Result)
	{
		if (!Test.HasAnyErrors())
		{
			return;
		}
		for (int32 NodeIndex = 0; NodeIndex < G.Snapshot.Nodes.Num(); ++NodeIndex)
		{
			const FFormatNode& Node = G.Snapshot.Nodes[NodeIndex];
			Test.AddInfo(FString::Printf(TEXT("layout %d '%s' at %s size %s"), NodeIndex, *Node.DebugTitle, *Node.Pos.ToString(), *Node.Size.ToString()));
		}
		for (const FString& Note : Result.Notes)
		{
			Test.AddInfo(FString::Printf(TEXT("note: %s"), *Note));
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterRecreatedSharedTokensTest, "Editor.BlueprintGraphFormatter.RecreatedSharedTokensWireIsClear", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterRecreatedSharedTokensTest::RunTest(const FString& Parameters)
{
	// The Shared Tokens wire into Header Font at Size Of may run direct or on a reroute,
	// but is never drawn behind a node.
	FLayoutResult Result;
	const FSyntheticGraphBuilder Formatted = FormattedRecreated(Result, TestParams());
	TestFalse(TEXT("the router found a clear path for every wire"), HasNote(Result, TEXT("No clear reroute path")));
	TestEqual(TEXT("the Shared Tokens wires are not drawn behind a node"), CountCurvesThroughNodes(*this, TEXT("Recreated"), Formatted, false, 10.f, FRecreated::SharedTokens), 0);
	CheckReroutes(*this, TEXT("Recreated"), Formatted, 2);
	ReportRecreatedLayout(*this, Formatted, Result);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterRecreatedExecWiresTest, "Editor.BlueprintGraphFormatter.RecreatedExecWiresClearNodes", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterRecreatedExecWiresTest::RunTest(const FString& Parameters)
{
	// The curve the editor draws, not the straight line between the pins, must clear every node.
	// The Then pins still run top to bottom.
	FLayoutResult Result;
	const FSyntheticGraphBuilder Formatted = FormattedRecreated(Result, TestParams());
	TestEqual(TEXT("no exec wire is drawn behind a node"), CountCurvesThroughNodes(*this, TEXT("Recreated"), Formatted, true, 8.f), 0);
	const float Then0 = Formatted.PinPos(Formatted.FindPin(FRecreated::IsValidA, false, true, 0)).Y;
	const float Then1 = Formatted.PinPos(Formatted.FindPin(FRecreated::IsValidB, false, true, 0)).Y;
	const float Then2 = Formatted.PinPos(Formatted.FindPin(FRecreated::Branch, false, true, 0)).Y;
	TestTrue(TEXT("the Sequence outputs lead to chains top to bottom"), Then0 < Then1 && Then1 < Then2);
	ReportRecreatedLayout(*this, Formatted, Result);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterRecreatedSequenceWiresTest, "Editor.BlueprintGraphFormatter.RecreatedSequenceExecWiresDoNotCross", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterRecreatedSequenceWiresTest::RunTest(const FString& Parameters)
{
	// The exec wires leaving the Sequence read left to right and top to bottom and never cross, drawn as the
	// editor draws them: a long near-vertical drop swings sideways, so straight lines between the pins prove nothing.
	constexpr float MinWireGap = 16.f;
	FLayoutResult Result;
	const FSyntheticGraphBuilder Formatted = FormattedRecreated(Result, TestParams());
	TArray<TArray<FVector2f>> Curves;
	TArray<int32> RootPins;
	TArray<FString> Labels;
	for (const FWireSegment& Wire : WireSegments(Formatted))
	{
		if (!Wire.bExec || SourceNodeOfWire(Formatted, Wire.FromPin) != FRecreated::Sequence)
		{
			continue;
		}
		// The sequence output pin this wire hangs from, followed back through its reroutes.
		int32 Root = Wire.FromPin;
		for (int32 Depth = 0; Formatted.Snapshot.Nodes[Formatted.Snapshot.Pins[Root].OwnerNode].Kind == EFormatNodeKind::Knot && Depth < Formatted.Snapshot.Nodes.Num(); ++Depth)
		{
			for (int32 KnotPin : Formatted.Snapshot.Nodes[Formatted.Snapshot.Pins[Root].OwnerNode].Pins)
			{
				if (!Formatted.Snapshot.Pins[KnotPin].bOutput && !Formatted.Snapshot.Pins[KnotPin].LinkedTo.IsEmpty())
				{
					Root = Formatted.Snapshot.Pins[KnotPin].LinkedTo[0];
					break;
				}
			}
		}
		Curves.Add(DrawnSpline(Wire.A, Wire.B));
		RootPins.Add(Root);
		Labels.Add(FString::Printf(TEXT("%s to %s"), *Wire.A.ToString(), *Wire.B.ToString()));
	}
	TestTrue(TEXT("the Sequence has exec wires to check"), Curves.Num() >= 3);
	for (int32 First = 0; First < Curves.Num(); ++First)
	{
		for (int32 Second = First + 1; Second < Curves.Num(); ++Second)
		{
			if (RootPins[First] != RootPins[Second])
			{
				TestFalse(*FString::Printf(TEXT("exec wires from different Sequence outputs do not cross: %s and %s"), *Labels[First], *Labels[Second]), CurvesCross(Curves[First], Curves[Second]));
				// Touching reads as crossing in the editor, so the curves also keep a gap of their own.
				TestTrue(*FString::Printf(TEXT("exec wires from different Sequence outputs keep clear of each other: %s and %s"), *Labels[First], *Labels[Second]),
					CurveClearance(Curves[First], Curves[Second]) >= MinWireGap);
			}
		}
	}
	ReportRecreatedLayout(*this, Formatted, Result);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterRecreatedGettersTest, "Editor.BlueprintGraphFormatter.RecreatedGettersSitBesideConsumers", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterRecreatedGettersTest::RunTest(const FString& Parameters)
{
	// Each getter sits left of its consumer within a couple of rows of the pin it feeds,
	// and no chain wire crosses a getter wire.
	FLayoutResult Result;
	const FSyntheticGraphBuilder Formatted = FormattedRecreated(Result, TestParams());
	for (int32 Getter = FRecreated::FirstTextGetter; Getter <= FRecreated::LastTextGetter; ++Getter)
	{
		const int32 OutPin = Formatted.FindDataPin(Getter, true, 0);
		const int32 InPin = Formatted.Snapshot.Pins[OutPin].LinkedTo[0];
		const int32 Consumer = Formatted.Snapshot.Pins[InPin].OwnerNode;
		TestTrue(*FString::Printf(TEXT("the Text getter %d sits left of '%s'"), Getter, *Formatted.Snapshot.Nodes[Consumer].DebugTitle), Formatted.RectOf(Getter).Right <= Formatted.RectOf(Consumer).Left);
		const float Distance = FMath::Abs(Formatted.PinPos(OutPin).Y - Formatted.PinPos(InPin).Y);
		TestTrue(*FString::Printf(TEXT("the Text getter %d feeds a pin %.0f units from its own row, at most 192 allowed"), Getter, Distance), Distance <= 192.f);
	}
	TArray<TArray<FVector2f>> ChainWires;
	TArray<TArray<FVector2f>> GetterWires;
	TArray<int32> ChainTargets;
	TArray<int32> GetterTargets;
	for (const FWireSegment& Wire : WireSegments(Formatted))
	{
		const int32 FromOwner = Formatted.Snapshot.Pins[Wire.FromPin].OwnerNode;
		const int32 ToOwner = Formatted.Snapshot.Pins[Wire.ToPin].OwnerNode;
		if (ToOwner != FRecreated::MobileA && ToOwner != FRecreated::MobileB)
		{
			continue;
		}
		if (SourceNodeOfWire(Formatted, Wire.FromPin) == FRecreated::MultiplierSelect)
		{
			ChainWires.Add(DrawnSpline(Wire.A, Wire.B));
			ChainTargets.Add(ToOwner);
		}
		else if (FromOwner >= FRecreated::FirstTextGetter && FromOwner <= FRecreated::LastTextGetter)
		{
			GetterWires.Add(DrawnSpline(Wire.A, Wire.B));
			GetterTargets.Add(ToOwner);
		}
	}
	TestEqual(TEXT("the multiplier chain reaches both Set Mobile Font Size Multiplier nodes"), ChainWires.Num(), 2);
	TestFalse(TEXT("the two chain wires do not cross"), ChainWires.Num() == 2 && CurvesCross(ChainWires[0], ChainWires[1]));
	// A getter wire and a chain wire meeting at one node end on neighboring pins and may touch there;
	// a getter wire cutting across the other node's chain wire is the long wire to catch.
	for (int32 GetterIndex = 0; GetterIndex < GetterWires.Num(); ++GetterIndex)
	{
		for (int32 ChainIndex = 0; ChainIndex < ChainWires.Num(); ++ChainIndex)
		{
			if (GetterTargets[GetterIndex] != ChainTargets[ChainIndex])
			{
				TestFalse(TEXT("a Text getter wire does not cross the multiplier chain wire of the other node"), CurvesCross(GetterWires[GetterIndex], ChainWires[ChainIndex]));
			}
		}
	}
	ReportRecreatedLayout(*this, Formatted, Result);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterRecreatedStableTest, "Editor.BlueprintGraphFormatter.RecreatedGraphSecondPressChangesNothing", BGF_TEST_FLAGS)
bool FBlueprintGraphFormatterRecreatedStableTest::RunTest(const FString& Parameters)
{
	// Rounds two and three on the recreated graph are empty.
	FSyntheticGraphBuilder G;
	BuildRecreatedGraph(G);
	CheckStableRoundsMeasuredReroutes(*this, TEXT("Recreated"), G, TestParams(), true);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
