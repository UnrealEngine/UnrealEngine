// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintGraphFormatterApi.h"

#include "ActiveGraphResolver.h"
#include "BlueprintGraphFormatterLog.h"
#include "BlueprintGraphFormatterSettings.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Framework/Application/SlateApplication.h"
#include "GraphEditor.h"
#include "GraphFormatterApplier.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Layout/GraphFormatterCore.h"
#include "Layout/GraphGeometryProvider.h"
#include "Layout/GraphSnapshotBuilder.h"
#include "SlateGraphGeometryProvider.h"

namespace
{
	FVector2f KnotPinOffset(const FGraphSnapshot& Snapshot, int32 Knot, bool bOutput)
	{
		for (int32 PinIndex : Snapshot.Nodes[Knot].Pins)
		{
			if (Snapshot.Pins[PinIndex].bOutput == bOutput)
			{
				return Snapshot.Pins[PinIndex].Offset;
			}
		}
		return FHeuristicGeometry::KnotPinOffset(bOutput);
	}

	FVector2f KnotSizeOf(const FFormatNode& Knot)
	{
		return Knot.Size.GetMax() > 0.f ? Knot.Size : FHeuristicGeometry::KnotSize;
	}

	/** Puts a reroute just left of its leftmost consumer, on the row where the wire arrives. Reroute consumers are placed first. */
	void PlaceKnotBeforeConsumers(const FGraphSnapshot& Snapshot, const FFormatParams& Params, const TArray<bool>& Frozen, int32 Knot, TArray<FVector2f>& Positions, TArray<uint8>& States)
	{
		if (States[Knot] != 0)
		{
			return;
		}
		States[Knot] = 1;

		bool bFoundConsumer = false;
		FVector2f ConsumerPin = FVector2f::ZeroVector;
		for (int32 PinIndex : Snapshot.Nodes[Knot].Pins)
		{
			const FFormatPin& Pin = Snapshot.Pins[PinIndex];
			if (!Pin.bOutput)
			{
				continue;
			}
			for (int32 LinkedIndex : Pin.LinkedTo)
			{
				const FFormatPin& Linked = Snapshot.Pins[LinkedIndex];
				if (Snapshot.Nodes[Linked.OwnerNode].Kind == EFormatNodeKind::Knot)
				{
					PlaceKnotBeforeConsumers(Snapshot, Params, Frozen, Linked.OwnerNode, Positions, States);
				}
				const FVector2f Candidate = Positions[Linked.OwnerNode] + Linked.Offset;
				if (!bFoundConsumer || Candidate.X < ConsumerPin.X)
				{
					ConsumerPin = Candidate;
					bFoundConsumer = true;
				}
			}
		}

		States[Knot] = 2;
		// A knot in a block outside the selection stays where the user left it, like every other node of that block.
		if (!bFoundConsumer || !Snapshot.Nodes[Knot].bMovable || Frozen[Knot])
		{
			return;
		}
		FVector2f NewPosition(ConsumerPin.X - KnotSizeOf(Snapshot.Nodes[Knot]).X - Params.GridSize, ConsumerPin.Y - KnotPinOffset(Snapshot, Knot, true).Y);
		if (Params.bSnapToGrid)
		{
			NewPosition.X = FMath::GridSnap(NewPosition.X, Params.GridSize);
			NewPosition.Y = FMath::GridSnap(NewPosition.Y, Params.GridSize);
		}
		Positions[Knot] = FVector2f(FMath::RoundToFloat(NewPosition.X), FMath::RoundToFloat(NewPosition.Y));
	}

	float WidthOf(const FFormatNode& Node)
	{
		return Node.Size.X > 0.f ? Node.Size.X : FHeuristicGeometry::MinNodeWidth;
	}

	/** Follows an output pin through any reroutes and collects the real input pins it feeds. */
	void CollectConsumerPins(const FGraphSnapshot& Snapshot, int32 OutputPin, int32 Depth, TArray<int32>& OutPins)
	{
		for (int32 LinkedIndex : Snapshot.Pins[OutputPin].LinkedTo)
		{
			const FFormatPin& Linked = Snapshot.Pins[LinkedIndex];
			if (Snapshot.Nodes[Linked.OwnerNode].Kind != EFormatNodeKind::Knot)
			{
				OutPins.Add(LinkedIndex);
				continue;
			}
			if (Depth > 32)
			{
				continue;
			}
			for (int32 KnotPin : Snapshot.Nodes[Linked.OwnerNode].Pins)
			{
				if (Snapshot.Pins[KnotPin].bOutput)
				{
					CollectConsumerPins(Snapshot, KnotPin, Depth + 1, OutPins);
				}
			}
		}
	}

	/** The To node must start right of the From node's right edge plus Gap. */
	struct FColumnRule
	{
		int32 From = INDEX_NONE;
		int32 To = INDEX_NONE;
		float Gap = 0.f;
		/** Exec rules apply only once the From node was pushed, so loops that run backward stay as laid out. */
		bool bOnlyWhenFromMoved = false;
	};

	TArray<FColumnRule> BuildColumnRules(const FGraphSnapshot& Snapshot, const FFormatParams& Params, const TArray<FVector2f>& Positions)
	{
		TArray<FColumnRule> Rules;
		for (int32 NodeIndex = 0; NodeIndex < Snapshot.Nodes.Num(); ++NodeIndex)
		{
			const FFormatNode& Node = Snapshot.Nodes[NodeIndex];
			if (Node.Kind == EFormatNodeKind::Knot || Node.Kind == EFormatNodeKind::Comment)
			{
				continue;
			}
			for (int32 PinIndex : Node.Pins)
			{
				const FFormatPin& Pin = Snapshot.Pins[PinIndex];
				if (!Pin.bOutput || Pin.bHidden)
				{
					continue;
				}
				TArray<int32> ConsumerPins;
				CollectConsumerPins(Snapshot, PinIndex, 0, ConsumerPins);
				for (int32 ConsumerPin : ConsumerPins)
				{
					const int32 ConsumerIndex = Snapshot.Pins[ConsumerPin].OwnerNode;
					const EFormatNodeKind ConsumerKind = Snapshot.Nodes[ConsumerIndex].Kind;
					if (ConsumerIndex == NodeIndex || ConsumerKind == EFormatNodeKind::Comment)
					{
						continue;
					}
					if (Pin.bExec)
					{
						if (Positions[NodeIndex].X < Positions[ConsumerIndex].X)
						{
							Rules.Add({ NodeIndex, ConsumerIndex, Params.ExecGapX, true });
						}
					}
					else if (Node.Kind == EFormatNodeKind::Pure || ConsumerKind == EFormatNodeKind::Pure)
					{
						Rules.Add({ NodeIndex, ConsumerIndex, Params.InputGapX, false });
					}
				}
			}
		}
		return Rules;
	}

	/** Pushes pure nodes right of their producers, then pushes their consumers and the exec chain after them to make room. */
	void PushNodesRightOfProducers(const FGraphSnapshot& Snapshot, const FFormatParams& Params, const TArray<bool>& Frozen, TArray<FVector2f>& Positions)
	{
		const TArray<FColumnRule> Rules = BuildColumnRules(Snapshot, Params, Positions);
		TArray<bool> Moved;
		Moved.Init(false, Snapshot.Nodes.Num());
		for (int32 Pass = 0; Pass < Snapshot.Nodes.Num() + 4; ++Pass)
		{
			bool bChanged = false;
			for (const FColumnRule& Rule : Rules)
			{
				const FFormatNode& ToNode = Snapshot.Nodes[Rule.To];
				if (!ToNode.bMovable || Frozen[Rule.To] || ToNode.Kind == EFormatNodeKind::Other || (Rule.bOnlyWhenFromMoved && !Moved[Rule.From]))
				{
					continue;
				}
				const float Needed = Positions[Rule.From].X + WidthOf(Snapshot.Nodes[Rule.From]) + Rule.Gap;
				if (Positions[Rule.To].X >= Needed - 0.5f)
				{
					continue;
				}
				Positions[Rule.To].X = Params.bSnapToGrid ? FMath::CeilToFloat(Needed / Params.GridSize) * Params.GridSize : FMath::CeilToFloat(Needed);
				Moved[Rule.To] = true;
				bChanged = true;
			}
			if (!bChanged)
			{
				break;
			}
		}
	}

	FSlateRect OriginalRectOf(const FGraphSnapshot& Snapshot, int32 NodeIndex)
	{
		const FFormatNode& Node = Snapshot.Nodes[NodeIndex];
		const FVector2f Size = Node.Kind == EFormatNodeKind::Knot ? KnotSizeOf(Node) : Node.Size;
		return FSlateRect(Node.Pos.X, Node.Pos.Y, Node.Pos.X + Size.X, Node.Pos.Y + Size.Y);
	}

	void GrowRect(FSlateRect& InOutRect, const FSlateRect& Other)
	{
		InOutRect.Left = FMath::Min(InOutRect.Left, Other.Left);
		InOutRect.Top = FMath::Min(InOutRect.Top, Other.Top);
		InOutRect.Right = FMath::Max(InOutRect.Right, Other.Right);
		InOutRect.Bottom = FMath::Max(InOutRect.Bottom, Other.Bottom);
	}

	/**
	 * Moves each comment box with its own content and keeps the box's original margins around that content.
	 * Content is whatever sat inside the box before, so a box never grows to take in other nodes.
	 */
	void MoveCommentsWithContent(const FGraphSnapshot& Snapshot, const TArray<bool>& Frozen, const TArray<FVector2f>& Positions, FLayoutResult& InOutResult)
	{
		TArray<int32> Comments;
		for (int32 NodeIndex = 0; NodeIndex < Snapshot.Nodes.Num(); ++NodeIndex)
		{
			if (Snapshot.Nodes[NodeIndex].Kind == EFormatNodeKind::Comment && Snapshot.Nodes[NodeIndex].bMovable && !Frozen[NodeIndex])
			{
				Comments.Add(NodeIndex);
			}
		}
		Comments.Sort([&Snapshot](int32 A, int32 B)
		{
			const FSlateRect RectA = OriginalRectOf(Snapshot, A);
			const FSlateRect RectB = OriginalRectOf(Snapshot, B);
			return RectA.GetSize2f().X * RectA.GetSize2f().Y < RectB.GetSize2f().X * RectB.GetSize2f().Y;
		});

		const FSlateRect EmptyRect(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX);
		TMap<int32, FSlateRect> FinalBounds;
		for (int32 CommentIndex : Comments)
		{
			const FSlateRect Original = OriginalRectOf(Snapshot, CommentIndex);
			// A box the core fitted to known contents keeps that fit, grown only where the column push since moved a
			// content node past its edge; this pass otherwise handles boxes the core left alone.
			if (const FSlateRect* CoreFit = InOutResult.NewCommentBounds.Find(CommentIndex))
			{
				FSlateRect Fit = *CoreFit;
				for (int32 NodeIndex = 0; NodeIndex < Snapshot.Nodes.Num(); ++NodeIndex)
				{
					const FFormatNode& Node = Snapshot.Nodes[NodeIndex];
					const FSlateRect OldRect = OriginalRectOf(Snapshot, NodeIndex);
					const bool bContent = NodeIndex != CommentIndex && Node.Kind != EFormatNodeKind::Comment
						&& (Original.ContainsPoint(OldRect.GetCenter2f()) || Snapshot.Nodes[CommentIndex].ContainedNodes.Contains(NodeIndex));
					if (bContent && Positions[NodeIndex] != Node.Pos)
					{
						GrowRect(Fit, OldRect.OffsetBy(Positions[NodeIndex] - Node.Pos));
					}
				}
				FinalBounds.Add(CommentIndex, Fit);
				InOutResult.NewCommentBounds.Add(CommentIndex, Fit);
				continue;
			}
			bool bHasContent = false;
			int32 ContentCount = 0;
			FSlateRect OldContent = EmptyRect;
			FSlateRect NewContent = EmptyRect;
			for (int32 NodeIndex = 0; NodeIndex < Snapshot.Nodes.Num(); ++NodeIndex)
			{
				if (NodeIndex == CommentIndex)
				{
					continue;
				}
				const FFormatNode& Node = Snapshot.Nodes[NodeIndex];
				const FSlateRect OldRect = OriginalRectOf(Snapshot, NodeIndex);
				const bool bInsideBefore = Original.ContainsPoint(OldRect.GetCenter2f());
				FSlateRect NewRect = OldRect.OffsetBy(Positions[NodeIndex] - Node.Pos);
				if (Node.Kind == EFormatNodeKind::Comment)
				{
					const FSlateRect* Inner = FinalBounds.Find(NodeIndex);
					if (!Inner || !bInsideBefore)
					{
						continue;
					}
					NewRect = *Inner;
				}
				else if (!bInsideBefore && !Snapshot.Nodes[CommentIndex].ContainedNodes.Contains(NodeIndex))
				{
					continue;
				}
				bHasContent = true;
				++ContentCount;
				GrowRect(OldContent, OldRect);
				GrowRect(NewContent, NewRect);
			}

			InOutResult.NewPositions.Remove(CommentIndex);
			InOutResult.NewCommentBounds.Remove(CommentIndex);
			InOutResult.CommentContentCounts.Remove(CommentIndex);
			if (!bHasContent)
			{
				FinalBounds.Add(CommentIndex, Original);
				continue;
			}
			// Nothing inside the box moved: it keeps its exact old bounds and reports no change.
			const auto SameEdge = [](float A, float B) { return FMath::IsNearlyEqual(A, B, 0.5f); };
			if (SameEdge(NewContent.Left, OldContent.Left) && SameEdge(NewContent.Top, OldContent.Top)
				&& SameEdge(NewContent.Right, OldContent.Right) && SameEdge(NewContent.Bottom, OldContent.Bottom))
			{
				FinalBounds.Add(CommentIndex, Original);
				continue;
			}
			const FSlateRect Bounds(
				FMath::RoundToFloat(NewContent.Left - (OldContent.Left - Original.Left)),
				FMath::RoundToFloat(NewContent.Top - (OldContent.Top - Original.Top)),
				FMath::RoundToFloat(NewContent.Right + (Original.Right - OldContent.Right)),
				FMath::RoundToFloat(NewContent.Bottom + (Original.Bottom - OldContent.Bottom)));
			FinalBounds.Add(CommentIndex, Bounds);
			const bool bUnchanged = FMath::IsNearlyEqual(Bounds.Left, Original.Left, 0.5f) && FMath::IsNearlyEqual(Bounds.Top, Original.Top, 0.5f)
				&& FMath::IsNearlyEqual(Bounds.Right, Original.Right, 0.5f) && FMath::IsNearlyEqual(Bounds.Bottom, Original.Bottom, 0.5f);
			if (!bUnchanged)
			{
				InOutResult.NewCommentBounds.Add(CommentIndex, Bounds);
				InOutResult.CommentContentCounts.Add(CommentIndex, ContentCount);
			}
		}
	}

	/**
	 * Headless runs the same core as the Format Graph key, so nodes and comment boxes land where the key puts them.
	 * It differs in one way: wiring stays as the user left it, so every existing reroute is kept and only spread
	 * along its wire. When any size or pin position was estimated, the column rules and the content-relative comment
	 * boxes below stand in for the measurements the estimate lacks.
	 */
	void AdjustLayoutForHeadless(const FGraphSnapshot& Snapshot, const FFormatParams& Params, bool bEstimatedGeometry, FLayoutResult& InOutResult)
	{
		// New Gets stay: they are layout, not the user's wiring, and their wires run direct. Each consumer keeps its reroutes,
		// except one left carrying nothing when a copy takes over its wire.
		InOutResult.NewReroutes.Reset();
		InOutResult.KnotsToRemove.Reset();

		// With a selection the core froze every block without a selected node. These passes honour the same set, so a
		// reroute or comment box in an unselected block never moves. An empty set means the whole graph is in scope.
		TArray<bool> Frozen = InOutResult.Frozen;
		if (Frozen.Num() != Snapshot.Nodes.Num())
		{
			Frozen.Init(false, Snapshot.Nodes.Num());
		}

		TArray<FVector2f> Positions;
		for (int32 NodeIndex = 0; NodeIndex < Snapshot.Nodes.Num(); ++NodeIndex)
		{
			const FVector2f* Moved = InOutResult.NewPositions.Find(NodeIndex);
			Positions.Add(Moved ? *Moved : Snapshot.Nodes[NodeIndex].Pos);
		}

		const TArray<FVector2f> CorePositions = Positions;
		if (bEstimatedGeometry)
		{
			PushNodesRightOfProducers(Snapshot, Params, Frozen, Positions);
		}

		TArray<uint8> States;
		States.Init(0, Snapshot.Nodes.Num());
		for (int32 NodeIndex = 0; NodeIndex < Snapshot.Nodes.Num(); ++NodeIndex)
		{
			if (Snapshot.Nodes[NodeIndex].Kind == EFormatNodeKind::Knot)
			{
				PlaceKnotBeforeConsumers(Snapshot, Params, Frozen, NodeIndex, Positions, States);
			}
		}

		for (int32 NodeIndex = 0; NodeIndex < Snapshot.Nodes.Num(); ++NodeIndex)
		{
			const FFormatNode& Node = Snapshot.Nodes[NodeIndex];
			if (Node.Kind == EFormatNodeKind::Comment || Node.Kind == EFormatNodeKind::Other || !Node.bMovable || Frozen[NodeIndex])
			{
				continue;
			}
			if (Positions[NodeIndex].Equals(Node.Pos, 0.5f))
			{
				InOutResult.NewPositions.Remove(NodeIndex);
			}
			else
			{
				InOutResult.NewPositions.Add(NodeIndex, Positions[NodeIndex]);
			}
		}
		// A new Get follows its consumer when the column rules move it, so it stays level with the pin it feeds. Nothing slides it
		// clear of other nodes and no box grows around it: a copy may overlap a node or a box edge, and its wire stays direct.
		for (FNewGetter& Getter : InOutResult.NewGetters)
		{
			if (!Getter.TargetPins.IsEmpty())
			{
				const int32 Consumer = Snapshot.Pins[Getter.TargetPins[0]].OwnerNode;
				Getter.Pos += Positions[Consumer] - CorePositions[Consumer];
			}
		}
		if (bEstimatedGeometry)
		{
			MoveCommentsWithContent(Snapshot, Frozen, Positions, InOutResult);
		}
	}

	FGraphFormatReport MakeReport(EGraphFormatOutcome Outcome, const TCHAR* Reason = TEXT(""))
	{
		FGraphFormatReport Report;
		Report.Outcome = Outcome;
		Report.Reason = Reason;
		return Report;
	}
}

FGraphFormatReport FBlueprintGraphFormatterApi::FormatGraph(UEdGraph* Graph)
{
	return FormatGraph(Graph, TSet<UEdGraphNode*>());
}

FGraphFormatReport FBlueprintGraphFormatterApi::FormatGraph(UEdGraph* Graph, const TSet<UEdGraphNode*>& Selection)
{
	// Every outcome writes one log line, so a run that did nothing still leaves evidence of why.
	const auto Skip = [Graph](const TCHAR* Reason)
	{
		UE_LOGF(LogBlueprintGraphFormatter, Log, "Headless format: '%ls' skipped, %ls.", Graph ? *Graph->GetName() : TEXT("null"), Reason);
		return MakeReport(EGraphFormatOutcome::Skipped, Reason);
	};
	if (!Graph)
	{
		return Skip(TEXT("graph is null"));
	}
	if (!Graph->GetSchema() || !Graph->GetSchema()->IsA<UEdGraphSchema_K2>())
	{
		return Skip(TEXT("not a Blueprint graph"));
	}
	if (FBlueprintEditorUtils::IsGraphReadOnly(Graph))
	{
		return Skip(TEXT("graph is read-only"));
	}
	if (Graph->Nodes.IsEmpty())
	{
		return Skip(TEXT("graph is empty"));
	}

	FActiveGraphContext Context;
	Context.Graph = Graph;
	Context.Selection = Selection;
	if (FSlateApplication::IsInitialized())
	{
		Context.GraphEditor = SGraphEditor::FindGraphEditorForGraph(Graph);
		Context.Panel = Context.GraphEditor.IsValid() ? Context.GraphEditor->GetGraphPanel() : nullptr;
	}

	const double StartTime = FPlatformTime::Seconds();
	FFormatParams Params = FFormatParams::FromSettings(*GetDefault<UBlueprintGraphFormatterSettings>());
	FSlateGraphGeometryProvider Geometry(Context.Panel);
	FGraphSnapshot Snapshot;
	FGraphSnapshotBuilder::Build(Graph, Context.Selection, Geometry, Snapshot);

	int32 Heuristic = 0;
	for (const FFormatNode& Node : Snapshot.Nodes)
	{
		Heuristic += Node.bUsedHeuristicGeometry ? 1 : 0;
	}

	FLayoutResult Result;
	FGraphFormatterCore::Format(Snapshot, Params, Result);
	AdjustLayoutForHeadless(Snapshot, Params, Heuristic > 0, Result);
	for (const FString& Note : Result.Notes)
	{
		UE_LOGF(LogBlueprintGraphFormatter, Warning, "  %ls", *Note);
	}
	if (Heuristic > 0)
	{
		UE_LOGF(LogBlueprintGraphFormatter, Warning, "Headless format: graph '%ls': %d node(s) used estimated sizes or pin positions, so the layout can differ from the Format Graph key.", *Graph->GetName(), Heuristic);
	}
	// With a selection the layout drops every block that has no selected node, so an empty result can mean either
	// "already formatted" or "the selection sat in no block" (a lone comment box, a node off the execution path).
	if (Snapshot.bSelectionScope && Result.NumBlocks == 0)
	{
		return Skip(TEXT("no execution block contains the selected nodes"));
	}
	if (Result.IsEmpty())
	{
		UE_LOGF(LogBlueprintGraphFormatter, Log, "Headless format: '%ls' %d block(s) checked, already formatted, nothing changed (%.1f ms).",
			*Graph->GetName(), Result.NumBlocks, (FPlatformTime::Seconds() - StartTime) * 1000.0);
		return MakeReport(EGraphFormatOutcome::AlreadyFormatted);
	}

	if (FGraphFormatterApplier::Apply(Context, Snapshot, Result) == 0)
	{
		UE_LOGF(LogBlueprintGraphFormatter, Warning, "Headless format: graph '%ls' computed a layout but nothing could be applied.", *Graph->GetName());
		return MakeReport(EGraphFormatOutcome::Failed, TEXT("layout could not be applied"));
	}
	UE_LOGF(LogBlueprintGraphFormatter, Log, "Headless format: '%ls' %d block(s), %d node position(s), %d comment box(es), %d bubble(s) in %.1f ms.",
		*Graph->GetName(), Result.NumBlocks, Result.NewPositions.Num(), Result.NewCommentBounds.Num(), Result.CommentsToShowBubble.Num(), (FPlatformTime::Seconds() - StartTime) * 1000.0);
	if (Result.NumAppliedGetters() > 0)
	{
		UE_LOGF(LogBlueprintGraphFormatter, Log, "Headless format: '%ls' %d Get node(s) added beside consumers too far from the original.", *Graph->GetName(), Result.NumAppliedGetters());
	}

	if (UBlueprint* Blueprint = FBlueprintEditorUtils::FindBlueprintForGraph(Graph))
	{
		Blueprint->MarkPackageDirty();
	}
	return MakeReport(EGraphFormatOutcome::Formatted);
}
