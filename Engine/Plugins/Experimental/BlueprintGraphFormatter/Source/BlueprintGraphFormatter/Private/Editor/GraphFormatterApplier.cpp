// Copyright Epic Games, Inc. All Rights Reserved.

#include "GraphFormatterApplier.h"

#include "ActiveGraphResolver.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphSchema.h"
#include "EdGraphNode_Comment.h"
#include "EdGraphSchema_K2_Actions.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/Blueprint.h"
#include "K2Node_Knot.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "GraphEditor.h"
#include "Layout/GraphSnapshot.h"
#include "ScopedTransaction.h"
#include "BlueprintGraphFormatterLog.h"

#define LOCTEXT_NAMESPACE "BlueprintGraphFormatter"

int32 FGraphFormatterApplier::Apply(const FActiveGraphContext& Context, const FGraphSnapshot& Snapshot, const FLayoutResult& Result)
{
	if (Result.IsEmpty() || !Context.Graph)
	{
		return 0;
	}

	const UEdGraphSchema* Schema = Context.Graph->GetSchema();
	int32 Changed = 0;

	FScopedTransaction Transaction(LOCTEXT("FormatGraphTransaction", "Format Blueprint Graph"));

	for (const TPair<int32, FVector2f>& Entry : Result.NewPositions)
	{
		UEdGraphNode* Node = Snapshot.SourceNodes.IsValidIndex(Entry.Key) ? Snapshot.SourceNodes[Entry.Key].Get() : nullptr;
		if (!Node)
		{
			UE_LOGF(LogBlueprintGraphFormatter, Warning, "Apply: node %d ('%ls') is no longer valid, position skipped.", Entry.Key, *Snapshot.Nodes[Entry.Key].DebugTitle);
			continue;
		}
		const FVector2f Snapped(FMath::RoundToFloat(Entry.Value.X), FMath::RoundToFloat(Entry.Value.Y));
		if (Schema)
		{
			Schema->SetNodePosition(Node, Snapped);
		}
		else
		{
			Node->Modify();
			Node->NodePosX = static_cast<int32>(Snapped.X);
			Node->NodePosY = static_cast<int32>(Snapped.Y);
		}
		++Changed;
	}

	for (const TPair<int32, FSlateRect>& Entry : Result.NewCommentBounds)
	{
		UEdGraphNode_Comment* Comment = Snapshot.SourceNodes.IsValidIndex(Entry.Key) ? Cast<UEdGraphNode_Comment>(Snapshot.SourceNodes[Entry.Key].Get()) : nullptr;
		if (!Comment)
		{
			continue;
		}
		// Says why a box changed: old and new rect, and how many nodes the fit counted inside it.
		const FFormatNode& Before = Snapshot.Nodes[Entry.Key];
		constexpr int32 MaxCommentTitle = 40;
		const FString Title = Before.DebugTitle.Len() > MaxCommentTitle ? Before.DebugTitle.Left(MaxCommentTitle) : Before.DebugTitle;
		UE_LOGF(LogBlueprintGraphFormatter, Log, "Comment '%ls' bounds (%.0f,%.0f,%.0f,%.0f) -> (%.0f,%.0f,%.0f,%.0f), contents %d node(s)",
			*Title, Before.Pos.X, Before.Pos.Y, Before.Size.X, Before.Size.Y,
			Entry.Value.Left, Entry.Value.Top, Entry.Value.Right - Entry.Value.Left, Entry.Value.Bottom - Entry.Value.Top, Result.CommentContentCounts.FindRef(Entry.Key));
		Comment->Modify();
		Comment->SetBounds(Entry.Value);
		++Changed;
	}

	for (int32 Index : Result.CommentsToShowBubble)
	{
		UEdGraphNode_Comment* Comment = Snapshot.SourceNodes.IsValidIndex(Index) ? Cast<UEdGraphNode_Comment>(Snapshot.SourceNodes[Index].Get()) : nullptr;
		if (!Comment)
		{
			continue;
		}
		Comment->Modify();
		// Mirrors what the details panel does when the bubble checkbox is ticked.
		Comment->bCommentBubbleVisible_InDetailsPanel = true;
		Comment->bCommentBubbleVisible = true;
		Comment->bCommentBubblePinned = true;
		++Changed;
	}

	bool bStructureChanged = false;
	// Every link change goes through the schema so both end nodes hear about it; wildcard and promotable nodes
	// retype or rebuild their pins on that notice, which a raw pin link would skip.
	const UEdGraphSchema* LinkSchema = Context.Graph->GetSchema();
	// Pins are looked up by owner and name at the moment they are wired: the snapshot's raw pointers may be stale
	// once a neighbor has rebuilt its pins on an earlier link change in this same apply.
	struct FPinRef
	{
		UEdGraphNode* Node = nullptr;
		FName Name;
		EEdGraphPinDirection Direction = EGPD_MAX;
		bool bOrphaned = false;
		// A node can hold a retained orphan pin and a live pin of the same name, so the orphan flag is part of the match.
		UEdGraphPin* Resolve() const
		{
			if (!Node)
			{
				return nullptr;
			}
			for (UEdGraphPin* Pin : Node->Pins)
			{
				if (Pin && Pin->PinName == Name && Pin->Direction == Direction && Pin->bOrphanedPin == bOrphaned)
				{
					return Pin;
				}
			}
			return nullptr;
		}
	};
	auto RefOf = [](UEdGraphPin* Pin)
	{
		FPinRef Ref;
		Ref.Node = Pin->GetOwningNode();
		Ref.Name = Pin->PinName;
		Ref.Direction = Pin->Direction;
		Ref.bOrphaned = Pin->bOrphanedPin;
		return Ref;
	};
	auto IsOrphanPin = [](const FPinRef& Ref)
	{
		const UEdGraphPin* Pin = Ref.Resolve();
		return Pin && Pin->bOrphanedPin;
	};
	// Taken before the first link change, while every snapshot pin pointer is still valid.
	TArray<FPinRef> SnapshotPinRefs;
	SnapshotPinRefs.Reserve(Snapshot.SourcePins.Num());
	for (UEdGraphPin* SnapshotPin : Snapshot.SourcePins)
	{
		SnapshotPinRefs.Add(SnapshotPin && SnapshotPin->GetOwningNode() ? RefOf(SnapshotPin) : FPinRef());
	}

	for (int32 Index : Result.KnotsToRemove)
	{
		UK2Node_Knot* Knot = Snapshot.SourceNodes.IsValidIndex(Index) ? Cast<UK2Node_Knot>(Snapshot.SourceNodes[Index].Get()) : nullptr;
		if (!Knot)
		{
			continue;
		}
		UEdGraphPin* In = Knot->GetInputPin();
		UEdGraphPin* Out = Knot->GetOutputPin();
		if (!In || !Out)
		{
			continue;
		}
		Context.Graph->Modify();
		Knot->Modify();
		// Every wire into the knot now feeds everything the knot fed. The links move with BreakLinkTo and MakeLinkTo,
		// as when the editor's reroute-on-wire command splits a wire, so no end node rebuilds its pins over it.
		// A knot that joins several wires loses none of them: each upstream pin is wired to each downstream pin.
		// A pin that no longer exists puts the wires already moved back on the knot, and the knot stays.
		TArray<FPinRef> Upstreams;
		for (UEdGraphPin* Upstream : In->LinkedTo)
		{
			Upstreams.Add(RefOf(Upstream));
		}
		TArray<FPinRef> Downstreams;
		for (UEdGraphPin* Downstream : Out->LinkedTo)
		{
			Downstreams.Add(RefOf(Downstream));
		}
		bool bReconnected = true;
		TArray<FPinRef> Rewired;
		for (const FPinRef& DownstreamRef : Downstreams)
		{
			UEdGraphPin* DownstreamPin = DownstreamRef.Resolve();
			if (!DownstreamPin)
			{
				bReconnected = false;
				continue;
			}
			DownstreamPin->GetOwningNode()->Modify();
			Out->BreakLinkTo(DownstreamPin);
			Rewired.Add(DownstreamRef);
			for (const FPinRef& UpstreamRef : Upstreams)
			{
				UEdGraphPin* UpstreamPin = UpstreamRef.Resolve();
				if (!UpstreamPin)
				{
					bReconnected = false;
					continue;
				}
				UpstreamPin->GetOwningNode()->Modify();
				UpstreamPin->MakeLinkTo(DownstreamPin);
			}
		}
		if (!bReconnected)
		{
			for (const FPinRef& DownstreamRef : Rewired)
			{
				UEdGraphPin* DownstreamPin = DownstreamRef.Resolve();
				if (!DownstreamPin)
				{
					continue;
				}
				for (const FPinRef& UpstreamRef : Upstreams)
				{
					if (UEdGraphPin* UpstreamPin = UpstreamRef.Resolve())
					{
						UpstreamPin->BreakLinkTo(DownstreamPin);
					}
				}
				Out->MakeLinkTo(DownstreamPin);
			}
			UE_LOGF(LogBlueprintGraphFormatter, Warning, "Apply: a pin on a wire through reroute '%ls' no longer exists, so the reroute stays in place.", *Knot->GetName());
			continue;
		}
		In->BreakAllPinLinks(false);
		Out->BreakAllPinLinks(false);
		Knot->DestroyNode();
		++Changed;
		bStructureChanged = true;
	}
	for (const FNewMergeKnot& Merge : Result.NewMergeKnots)
	{
		const FPinRef TargetRef = SnapshotPinRefs.IsValidIndex(Merge.TargetPin) ? SnapshotPinRefs[Merge.TargetPin] : FPinRef();
		if (!TargetRef.Node)
		{
			UE_LOGF(LogBlueprintGraphFormatter, Warning, "Apply: a pin chosen for a merge reroute no longer exists, reroute skipped.");
			continue;
		}
		// Breaking the last link of an orphaned pin removes the pin (UK2Node::PinConnectionListChanged), so such a
		// wire is never moved onto a reroute.
		bool bOrphan = IsOrphanPin(TargetRef);
		for (int32 SourceIndex : Merge.SourcePins)
		{
			bOrphan |= SnapshotPinRefs.IsValidIndex(SourceIndex) && IsOrphanPin(SnapshotPinRefs[SourceIndex]);
		}
		if (bOrphan)
		{
			UE_LOGF(LogBlueprintGraphFormatter, Log, "Apply: a wire into '%ls' ends at an orphaned pin, so the merge keeps its direct wires.", *TargetRef.Node->GetName());
			continue;
		}
		Context.Graph->Modify();
		TargetRef.Node->Modify();
		const FVector2f Snapped(FMath::RoundToFloat(Merge.Pos.X), FMath::RoundToFloat(Merge.Pos.Y));
		UK2Node_Knot* Knot = FEdGraphSchemaAction_K2NewNode::SpawnNode<UK2Node_Knot>(Context.Graph, FDeprecateSlateVector2D(Snapped), EK2NewNodeFlags::None);
		LinkSchema->SetNodePosition(Knot, Snapped);
		// Each wire moves onto the knot in turn with BreakLinkTo and MakeLinkTo, the calls the editor's own
		// reroute-on-wire command uses, so neither end node is told and none rebuilds its pins.
		// The reroutes that sat on these wires were removed above and handed each source a direct link to the pin.
		bool bConnected = true;
		TArray<FPinRef> Broken;
		for (int32 SourceIndex : Merge.SourcePins)
		{
			const FPinRef SourceRef = SnapshotPinRefs.IsValidIndex(SourceIndex) ? SnapshotPinRefs[SourceIndex] : FPinRef();
			UEdGraphPin* Source = SourceRef.Resolve();
			UEdGraphPin* Target = TargetRef.Resolve();
			if (!Source || !Target)
			{
				bConnected = false;
				continue;
			}
			Source->GetOwningNode()->Modify();
			if (Source->LinkedTo.Contains(Target))
			{
				Source->BreakLinkTo(Target);
				Broken.Add(SourceRef);
			}
			Source->MakeLinkTo(Knot->GetInputPin());
		}
		UEdGraphPin* Target = TargetRef.Resolve();
		if (Target)
		{
			Knot->GetOutputPin()->MakeLinkTo(Target);
		}
		bConnected &= Target != nullptr;
		Knot->PostReconstructNode();
		if (!bConnected)
		{
			UE_LOGF(LogBlueprintGraphFormatter, Warning, "Apply: a pin on the merge reroute into '%ls' no longer exists; the direct wires were restored.", *TargetRef.Node->GetName());
			Knot->GetInputPin()->BreakAllPinLinks(false);
			Knot->GetOutputPin()->BreakAllPinLinks(false);
			Knot->DestroyNode();
			for (const FPinRef& BrokenRef : Broken)
			{
				UEdGraphPin* Source = BrokenRef.Resolve();
				UEdGraphPin* RestoredTarget = TargetRef.Resolve();
				if (Source && RestoredTarget)
				{
					Source->MakeLinkTo(RestoredTarget);
				}
			}
			continue;
		}
		++Changed;
		bStructureChanged = true;
	}
	for (const FNewReroute& Reroute : Result.NewReroutes)
	{
		const FPinRef SourceRef = SnapshotPinRefs.IsValidIndex(Reroute.SourcePin) ? SnapshotPinRefs[Reroute.SourcePin] : FPinRef();
		if (!SourceRef.Node)
		{
			UE_LOGF(LogBlueprintGraphFormatter, Warning, "Apply: a pin chosen for rerouting no longer exists, reroute skipped.");
			continue;
		}
		TArray<FPinRef> TargetRefs;
		bool bOrphan = IsOrphanPin(SourceRef);
		for (const FNewRerouteKnot& Knot : Reroute.Knots)
		{
			for (int32 TargetIndex : Knot.TargetPins)
			{
				TargetRefs.Add(SnapshotPinRefs.IsValidIndex(TargetIndex) ? SnapshotPinRefs[TargetIndex] : FPinRef());
				bOrphan |= IsOrphanPin(TargetRefs.Last());
			}
		}
		// An orphaned pin loses itself with its last link, so its wires stay direct (see the merge pass above).
		if (bOrphan)
		{
			UE_LOGF(LogBlueprintGraphFormatter, Log, "Apply: a wire from '%ls' touches an orphaned pin, so its reroutes are not placed.", *SourceRef.Node->GetName());
			continue;
		}
		Context.Graph->Modify();
		SourceRef.Node->Modify();
		// The reroutes split wires that already exist, so each link moves with BreakLinkTo and MakeLinkTo, the calls
		// the editor's own reroute-on-wire command uses. Neither notifies the end nodes, so a node that rebuilds its
		// pins on a connection change (the Class pin of Construct Object) keeps its other links.
		TArray<FPinRef> MovedTargets;
		TArray<UK2Node_Knot*> Spawned;
		bool bConnected = true;
		int32 TargetCursor = 0;
		for (const FNewRerouteKnot& Planned : Reroute.Knots)
		{
			const FVector2f Snapped(FMath::RoundToFloat(Planned.Pos.X), FMath::RoundToFloat(Planned.Pos.Y));
			UK2Node_Knot* Knot = FEdGraphSchemaAction_K2NewNode::SpawnNode<UK2Node_Knot>(Context.Graph, FDeprecateSlateVector2D(Snapped), EK2NewNodeFlags::None);
			// SpawnNode snaps the node to the editor grid. A reroute has to stay exactly where the plan put it, or the
			// next press sees it off its spot and rebuilds it.
			LinkSchema->SetNodePosition(Knot, Snapped);
			if (UEdGraphPin* Feed = Planned.Parent == INDEX_NONE ? SourceRef.Resolve() : Spawned[Planned.Parent]->GetOutputPin())
			{
				Feed->MakeLinkTo(Knot->GetInputPin());
			}
			else
			{
				bConnected = false;
			}
			for (int32 i = 0; i < Planned.TargetPins.Num(); ++i)
			{
				const FPinRef& TargetRef = TargetRefs[TargetCursor++];
				UEdGraphPin* Source = SourceRef.Resolve();
				UEdGraphPin* Target = TargetRef.Resolve();
				if (!Source || !Target)
				{
					bConnected = false;
					continue;
				}
				Target->GetOwningNode()->Modify();
				// The wire is direct here: the reroutes that sat on it were removed above, and a reroute kept on a loop
				// wire carries one exec link and so feeds no planned target.
				Source->BreakLinkTo(Target);
				Knot->GetOutputPin()->MakeLinkTo(Target);
				MovedTargets.Add(TargetRef);
			}
			Knot->PostReconstructNode();
			Spawned.Add(Knot);
			++Changed;
		}
		if (!bConnected)
		{
			// A pin went missing since the snapshot: the new reroutes go and every moved wire runs direct again.
			UE_LOGF(LogBlueprintGraphFormatter, Warning, "Apply: a pin on the reroute tree from '%ls' no longer exists; the direct wires were restored.", *SourceRef.Node->GetName());
			for (UK2Node_Knot* Knot : Spawned)
			{
				Knot->GetInputPin()->BreakAllPinLinks(false);
				Knot->GetOutputPin()->BreakAllPinLinks(false);
				Knot->DestroyNode();
			}
			Changed -= Spawned.Num();
			for (const FPinRef& MovedRef : MovedTargets)
			{
				UEdGraphPin* Source = SourceRef.Resolve();
				UEdGraphPin* Target = MovedRef.Resolve();
				if (Source && Target)
				{
					Source->MakeLinkTo(Target);
				}
			}
			continue;
		}
		bStructureChanged = true;
	}
	if (bStructureChanged)
	{
		if (UBlueprint* Blueprint = FBlueprintEditorUtils::FindBlueprintForGraph(Context.Graph))
		{
			FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
		}
	}

	if (Changed > 0)
	{
		if (Context.GraphEditor.IsValid())
		{
			Context.GraphEditor->NotifyGraphChanged();
		}
		else
		{
			Context.Graph->NotifyGraphChanged();
		}
	}
	else
	{
		Transaction.Cancel();
	}
	return Changed;
}

#undef LOCTEXT_NAMESPACE
