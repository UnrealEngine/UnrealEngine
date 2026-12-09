// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GraphFormatterCore.h"
#include "FormatterLayoutState.h"

namespace
{
	/**
	 * One run of the passes. Snapshot holds the original nodes first, NumBaseNodes of them, and then one new Get per entry of
	 * AppliedSplits. OutMoreSplits receives the consumers the router found too far from their Get in this run.
	 */
	void FormatOnce(const FGraphSnapshot& Snapshot, int32 NumBaseNodes, const TArray<FGetterSplit>& AppliedSplits, const FFormatParams& Params, FLayoutResult& OutResult, TArray<FGetterSplit>& OutMoreSplits)
	{
		using namespace BlueprintGraphFormatter;

		FLayoutState S(Snapshot, Params);

		DiscoverBlocks(S);
		RestrictToSelectedBlocks(S);
		MarkDisposableReroutes(S);
		SnapAllMovable(S);
		if (Params.bLayoutExecChains)
		{
			LayoutExecChains(S);
		}
		PlaceInputs(S);
		PlaceKnots(S);
		ResolveOverlaps(S);
		// Reroutes inside a block are part of its footprint, so they exist before comments fit and blocks stack.
		// Wires between blocks wait until stacking fixes both ends, so no fitted box holds their reroutes.
		RouteWiresAroundNodes(S, EWireRouteScope::WithinBlocks);
		FitComments(S);
		StackBlocks(S);
		ReportCommentConflicts(S);
		RouteWiresAroundNodes(S, EWireRouteScope::AcrossBlocks);
		FinishRerouteRemoval(S);

		// Node positions are stored as integers. Compare and emit whole units so a run on an already
		// formatted graph finds nothing to do instead of chasing sub-pixel differences forever.
		constexpr float Tolerance = 0.5f;
		auto RoundRect = [](const FSlateRect& R)
		{
			return FSlateRect(FMath::RoundToFloat(R.Left), FMath::RoundToFloat(R.Top), FMath::RoundToFloat(R.Right), FMath::RoundToFloat(R.Bottom));
		};
		for (int32 NodeIndex = 0; NodeIndex < NumBaseNodes; ++NodeIndex)
		{
			const FFormatNode& Node = Snapshot.Nodes[NodeIndex];
			if (!Node.bMovable || (S.Frozen[NodeIndex] && !S.Pushed[NodeIndex]) || Node.Kind == EFormatNodeKind::Other || S.KnotsToRemove.Contains(NodeIndex))
			{
				continue;
			}
			if (Node.Kind == EFormatNodeKind::Comment)
			{
				if (const FSlateRect* Fitted = S.CommentBounds.Find(NodeIndex))
				{
					const FSlateRect Rounded = RoundRect(*Fitted);
					const FSlateRect Original(Node.Pos.X, Node.Pos.Y, Node.Pos.X + Node.Size.X, Node.Pos.Y + Node.Size.Y);
					const bool bSame = FMath::IsNearlyEqual(Rounded.Left, Original.Left, Tolerance)
						&& FMath::IsNearlyEqual(Rounded.Top, Original.Top, Tolerance)
						&& FMath::IsNearlyEqual(Rounded.Right, Original.Right, Tolerance)
						&& FMath::IsNearlyEqual(Rounded.Bottom, Original.Bottom, Tolerance);
					if (!bSame)
					{
						OutResult.NewCommentBounds.Add(NodeIndex, Rounded);
						const TArray<int32>* Counted = S.CommentContents.Find(NodeIndex);
						Counted = Counted ? Counted : S.SpanningCommentContents.Find(NodeIndex);
						OutResult.CommentContentCounts.Add(NodeIndex, Counted ? Counted->Num() : 0);
					}
					if (Params.bShowCommentBubbles && !Node.bBubbleVisible)
					{
						OutResult.CommentsToShowBubble.Add(NodeIndex);
					}
					continue;
				}
			}
			const FVector2f Rounded(FMath::RoundToFloat(S.Pos[NodeIndex].X), FMath::RoundToFloat(S.Pos[NodeIndex].Y));
			// A reroute the router kept already sits on its plan, within the router's own tolerance. It is never nudged.
			const bool bKeptInPlace = S.KeptKnots.IsValidIndex(NodeIndex) && S.KeptKnots[NodeIndex] && Rounded.Equals(Node.Pos, KeepTolerance);
			if (!bKeptInPlace && !Rounded.Equals(Node.Pos, Tolerance))
			{
				OutResult.NewPositions.Add(NodeIndex, Rounded);
			}
		}

		// Each copy of a Get reports where it landed and the one consumer pin it feeds. Its index in the snapshot is the split's,
		// and every copy is reported, so a planned reroute that starts at a copy's output pin finds it by that index.
		for (int32 SplitIndex = 0; SplitIndex < AppliedSplits.Num(); ++SplitIndex)
		{
			const int32 CopyNode = NumBaseNodes + SplitIndex;
			FNewGetter Planned;
			Planned.SourceNode = AppliedSplits[SplitIndex].SourceNode;
			Planned.Pos = FVector2f(FMath::RoundToFloat(S.Pos[CopyNode].X), FMath::RoundToFloat(S.Pos[CopyNode].Y));
			// A consumer that a rerun left outside the selection keeps its wire: the copy is reported with no pin and not applied.
			// The reroute plans below drop every net with a frozen end, so that consumer's wire is never rerouted either.
			if (!S.Frozen[Snapshot.Pins[AppliedSplits[SplitIndex].TargetPin].OwnerNode])
			{
				Planned.TargetPins.Add(AppliedSplits[SplitIndex].TargetPin);
			}
			OutResult.NewGetters.Add(MoveTemp(Planned));
		}

		// The router already skips nets that touch frozen nodes; this keeps the contract even if a pass regresses.
		for (int32 RerouteIndex = 0; RerouteIndex < S.NewReroutes.Num(); ++RerouteIndex)
		{
			// A plan the existing reroutes already match changes nothing.
			if (S.NewRerouteKept[RerouteIndex])
			{
				continue;
			}
			const FNewReroute& Reroute = S.NewReroutes[RerouteIndex];
			bool bFrozen = S.Frozen[S.Pin(Reroute.SourcePin).OwnerNode];
			for (const FNewRerouteKnot& Knot : Reroute.Knots)
			{
				for (int32 Target : Knot.TargetPins)
				{
					bFrozen |= S.Frozen[S.Pin(Target).OwnerNode];
				}
				bFrozen |= Knot.MergeTargetPin != INDEX_NONE && S.Frozen[S.Pin(Knot.MergeTargetPin).OwnerNode];
			}
			if (!bFrozen)
			{
				OutResult.NewReroutes.Add(Reroute);
			}
		}
		for (const FNewMergeKnot& Merge : S.NewMergeKnots)
		{
			bool bFrozen = S.Frozen[S.Pin(Merge.TargetPin).OwnerNode];
			for (int32 Source : Merge.SourcePins)
			{
				bFrozen |= S.Frozen[S.Pin(Source).OwnerNode];
			}
			if (!bFrozen)
			{
				OutResult.NewMergeKnots.Add(Merge);
			}
		}
		// A net with a frozen end is never split, so a reroute that serves a frozen consumer keeps that wire here and is frozen with it.
		for (int32 Knot : S.KnotsToRemove)
		{
			if (!S.Frozen[Knot])
			{
				OutResult.KnotsToRemove.AddUnique(Knot);
			}
		}
		OutResult.Notes.Append(S.Notes);
		OutResult.Infos.Append(S.Infos);
		OutResult.NumBlocks = S.Blocks.Num();
		// Callers index this by their own nodes, so the copies of Gets are left off.
		OutResult.Frozen = S.Frozen;
		OutResult.Frozen.SetNum(NumBaseNodes);
		OutMoreSplits = S.GetterSplits;
		for (int32 BlockIndex = 0; BlockIndex < S.Blocks.Num(); ++BlockIndex)
		{
			const FFormatBlock& Block = S.Blocks[BlockIndex];
			int32 Exec = 0, Pure = 0, Knots = 0, Moved = 0;
			for (int32 Node : Block.Nodes)
			{
				const EFormatNodeKind Kind = Snapshot.Nodes[Node].Kind;
				Exec += (Kind == EFormatNodeKind::Entry || Kind == EFormatNodeKind::Exec) ? 1 : 0;
				Pure += Kind == EFormatNodeKind::Pure ? 1 : 0;
				Knots += Kind == EFormatNodeKind::Knot ? 1 : 0;
				Moved += OutResult.NewPositions.Contains(Node) ? 1 : 0;
			}
			static const TCHAR* CategoryNames[] = { TEXT("initialization"), TEXT("input override"), TEXT("gameplay"), TEXT("user input"), TEXT("visualization"), TEXT("not an event") };
			const FFormatNode& Root = Snapshot.Nodes[Block.Root];
			const TCHAR* RootKind = Root.Kind == EFormatNodeKind::Entry ? CategoryNames[FMath::Clamp(static_cast<int32>(Root.EventCategory), 0, 5)]
				: Root.Kind == EFormatNodeKind::Pure ? TEXT("pure root") : TEXT("loose exec");
			OutResult.BlockSummaries.Add(FString::Printf(TEXT("block %d root '%s' (%s): %d exec, %d pure, %d reroute, %d shared pure, %d comment(s); %d node(s) moved"),
				BlockIndex, *Snapshot.Nodes[Block.Root].DebugTitle, RootKind, Exec, Pure, Knots, Block.SharedPureNodes.Num(), Block.Comments.Num(), Moved));
		}
	}

	void FormatWithGetters(const FGraphSnapshot& Snapshot, const FFormatParams& Params, FLayoutResult& OutResult)
	{
		// Far consumers get their own Get, which moves nodes, so the passes rerun until the router asks for no more.
		// Splits are only added, so the runs end.
		constexpr int32 MaxGetterRuns = 4;
		const int32 NumBaseNodes = Snapshot.Nodes.Num();
		TArray<FGetterSplit> Splits;
		for (int32 Run = 0; Run < MaxGetterRuns; ++Run)
		{
			FGraphSnapshot WithGetters;
			if (!Splits.IsEmpty())
			{
				BlueprintGraphFormatter::AddDuplicateGetters(Snapshot, Splits, WithGetters);
			}
			FLayoutResult RunResult;
			TArray<FGetterSplit> More;
			FormatOnce(Splits.IsEmpty() ? Snapshot : WithGetters, NumBaseNodes, Splits, Params, RunResult, More);
			const bool bLastRun = More.IsEmpty() || Run + 1 == MaxGetterRuns;
			if (bLastRun && !More.IsEmpty())
			{
				RunResult.Notes.Add(TEXT("Some Gets still have consumers too far from them after several rounds of reading them again; their wires run direct."));
			}
			if (bLastRun)
			{
				OutResult = MoveTemp(RunResult);
				return;
			}
			Splits.Append(More);
		}
	}
}

void FGraphFormatterCore::Format(const FGraphSnapshot& Snapshot, const FFormatParams& Params, FLayoutResult& OutResult)
{
	FormatWithGetters(Snapshot, Params, OutResult);
	if (!Snapshot.bSelectionScope || OutResult.Frozen.Num() != Snapshot.Nodes.Num())
	{
		return;
	}

	// A block pushed clear of a selected block stood in its old place while the selected block was laid out, so it was an
	// obstacle there. The selected block is laid out again with the pushed blocks moved, the way the next press sees them.
	FGraphSnapshot Pushed = Snapshot;
	TMap<int32, FVector2f> PushedPositions;
	for (const TPair<int32, FVector2f>& Entry : OutResult.NewPositions)
	{
		if (OutResult.Frozen[Entry.Key])
		{
			Pushed.Nodes[Entry.Key].Pos = Entry.Value;
			PushedPositions.Add(Entry.Key, Entry.Value);
		}
	}
	if (PushedPositions.IsEmpty())
	{
		return;
	}
	FLayoutResult Relaid;
	FormatWithGetters(Pushed, Params, Relaid);
	// Positions are absolute, so a pushed node the second layout leaves alone keeps the position the first one gave it.
	for (const TPair<int32, FVector2f>& Entry : PushedPositions)
	{
		if (!Relaid.NewPositions.Contains(Entry.Key))
		{
			Relaid.NewPositions.Add(Entry.Key, Entry.Value);
		}
	}
	for (const FString& Info : OutResult.Infos)
	{
		if (Info.Contains(TEXT("so they clear the formatted block")))
		{
			Relaid.Infos.Add(Info);
		}
	}
	OutResult = MoveTemp(Relaid);
}
