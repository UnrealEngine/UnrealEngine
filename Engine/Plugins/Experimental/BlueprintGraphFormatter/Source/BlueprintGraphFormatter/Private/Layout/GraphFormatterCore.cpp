// Copyright Epic Games, Inc. All Rights Reserved.

#include "GraphFormatterCore.h"
#include "FormatterLayoutState.h"

void FGraphFormatterCore::Format(const FGraphSnapshot& Snapshot, const FFormatParams& Params, FLayoutResult& OutResult)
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
	// A wire between two blocks can only be routed once stacking has fixed both ends, so its reroutes are not in
	// any fitted box; a box that spans blocks is sized to their nodes, not to the wires between them.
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
	for (int32 NodeIndex = 0; NodeIndex < Snapshot.Nodes.Num(); ++NodeIndex)
	{
		const FFormatNode& Node = Snapshot.Nodes[NodeIndex];
		if (!Node.bMovable || S.Frozen[NodeIndex] || Node.Kind == EFormatNodeKind::Other || S.KnotsToRemove.Contains(NodeIndex))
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
	OutResult.Frozen = S.Frozen;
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
