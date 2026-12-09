// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FormatterLayoutState.h"

namespace BlueprintGraphFormatter
{
namespace Private
{
	/** Every real node of an exec subtree: the node, the inputs it owns, and its tree children, recursively. */
	void GatherExecSubtreeNodes(const FLayoutState& S, int32 Node, TArray<int32>& Out)
	{
		Out.Add(Node);
		for (int32 EdgeIndex : S.OwnedInputEdges[Node])
		{
			GatherExecSubtreeNodes(S, S.InputEdges[EdgeIndex].SourceNode, Out);
		}
		for (int32 EdgeIndex : S.ExecChildEdges[Node])
		{
			GatherExecSubtreeNodes(S, S.ExecEdges[EdgeIndex].TargetNode, Out);
		}
	}

	/**
	 * How far down the chain under Child must move to clear the nodes, comment boxes and, with bCountWires,
	 * the exec wire rows of the chains placed before it.
	 */
	float LaterChainShift(const FLayoutState& S, int32 Child, const TArray<int32>& PlacedNodes, bool bCountWires)
	{
		TArray<int32> OwnNodes;
		GatherExecSubtreeNodes(S, Child, OwnNodes);
		// A comment box around this branch alone has its title above those nodes, so the title needs the gap too.
		// A box that also holds an earlier branch has its title above that branch and adds nothing.
		TMap<int32, float> BoxAboveByNode;
		for (const TPair<int32, TArray<int32>>& Comment : S.CommentContents)
		{
			bool bOwnOnly = false;
			for (int32 Own : OwnNodes)
			{
				bOwnOnly |= Comment.Value.Contains(Own);
			}
			for (int32 Other : PlacedNodes)
			{
				bOwnOnly &= !Comment.Value.Contains(Other);
			}
			if (!bOwnOnly)
			{
				continue;
			}
			// The title is measured at the width the box will be fitted to, read from its contents, so the
			// box's current size plays no part and a second press computes the same shift.
			FSlateRect Content = FLayoutState::EmptyRect();
			for (int32 Member : Comment.Value)
			{
				if (S.Node(Member).Kind != EFormatNodeKind::Knot)
				{
					Content = FLayoutState::Union(Content, S.Rect(Member));
				}
			}
			const float ContentWidth = FLayoutState::IsEmptyRect(Content) ? 0.f : Content.Right - Content.Left;
			const float BoxTop = S.CommentTitleHeight(Comment.Key, FittedCommentWidth(S, Comment.Key, ContentWidth)) + S.P.CommentPaddingTop;
			const float Above = BoxTop + S.CommentBubbleHeight(Comment.Key);
			// Only the nodes inside the box carry its title; a box around an input below the row shifts nothing.
			for (int32 Own : OwnNodes)
			{
				if (Comment.Value.Contains(Own))
				{
					BoxAboveByNode.Add(Own, FMath::Max(BoxAboveByNode.FindRef(Own), Above));
				}
			}
		}
		// The later chain clears the whole chain above it: its highest node, input trees included, is measured
		// against every earlier node inside the columns the chain spans, not only the node it sits over.
		float OwnLeft = TNumericLimits<float>::Max();
		float OwnRight = -TNumericLimits<float>::Max();
		float OwnTop = TNumericLimits<float>::Max();
		for (int32 Own : OwnNodes)
		{
			const FSlateRect OwnRect = S.Rect(Own);
			OwnLeft = FMath::Min(OwnLeft, OwnRect.Left);
			OwnRight = FMath::Max(OwnRight, OwnRect.Right);
			// The node's comment bubble hangs above it and needs the gap too.
			OwnTop = FMath::Min(OwnTop, OwnRect.Top - FMath::Max(S.Node(Own).BubbleHeight, BoxAboveByNode.FindRef(Own)));
		}
		// A box around the earlier branch ends CommentPaddingBottom below its nodes, so the gap is at least that.
		const float Gap = FMath::Max(S.P.BranchGapY, S.P.CommentPaddingBottom);
		float Shift = 0.f;
		for (int32 Other : PlacedNodes)
		{
			const FSlateRect OtherRect = S.Rect(Other);
			if (OwnLeft < OtherRect.Right && OtherRect.Left < OwnRight)
			{
				Shift = FMath::Max(Shift, OtherRect.Bottom + Gap - OwnTop);
			}
		}
		if (bCountWires)
		{
			// A box holding an earlier chain node and none of this one ends CommentPaddingBottom below its lowest content.
			// When it reaches across this chain's columns, the chain clears that content by the same gap as a node.
			for (const TPair<int32, TArray<int32>>& Comment : S.CommentContents)
			{
				bool bHoldsPlaced = false;
				bool bHoldsOwn = false;
				FSlateRect Content = FLayoutState::EmptyRect();
				for (int32 Member : Comment.Value)
				{
					bHoldsPlaced |= PlacedNodes.Contains(Member);
					bHoldsOwn |= OwnNodes.Contains(Member);
					if (S.Node(Member).Kind != EFormatNodeKind::Knot)
					{
						Content = FLayoutState::Union(Content, S.Rect(Member));
					}
				}
				if (!bHoldsPlaced || bHoldsOwn || FLayoutState::IsEmptyRect(Content))
				{
					continue;
				}
				if (OwnLeft < Content.Right + S.P.CommentPaddingX && Content.Left - S.P.CommentPaddingX < OwnRight)
				{
					Shift = FMath::Max(Shift, Content.Bottom + Gap - OwnTop);
				}
			}
			for (const FExecEdge& Edge : S.ExecEdges)
			{
				if (!Edge.bTreeEdge || Edge.bLoop || !PlacedNodes.Contains(Edge.TargetNode))
				{
					continue;
				}
				if (OwnLeft < FMath::Max(S.PinX(Edge.SourcePin), S.PinX(Edge.TargetPin)) && FMath::Min(S.PinX(Edge.SourcePin), S.PinX(Edge.TargetPin)) < OwnRight)
				{
					Shift = FMath::Max(Shift, S.PinY(Edge.TargetPin) + Gap - OwnTop);
				}
			}
		}
		return Shift;
	}

	/** True when Node sits in the exec tree under Ancestor. */
	bool IsInExecSubtree(const FLayoutState& S, int32 Node, int32 Ancestor)
	{
		for (int32 Depth = 0; Node != INDEX_NONE && Depth < S.Snapshot.Nodes.Num(); ++Depth)
		{
			if (Node == Ancestor)
			{
				return true;
			}
			Node = S.ExecParent[Node];
		}
		return false;
	}

	/** True when Source sits in the exec subtree of a tree sibling placed before Target. */
	bool IsInEarlierSiblingSubtree(const FLayoutState& S, int32 Source, int32 Target)
	{
		const int32 Parent = S.ExecParent[Target];
		if (Parent == INDEX_NONE)
		{
			return false;
		}
		for (int32 EdgeIndex : S.ExecChildEdges[Parent])
		{
			const int32 Sibling = S.ExecEdges[EdgeIndex].TargetNode;
			if (Sibling == Target)
			{
				return false;
			}
			if (IsInExecSubtree(S, Source, Sibling))
			{
				return true;
			}
		}
		return false;
	}

	/**
	 * True when a merge wire into Child comes from inside an earlier sibling's chain. PushMergeTargetsRight then moves
	 * Child past that wire's source, so Child's input tree never sits in the shared column gap.
	 */
	bool IsMergedFromEarlierSibling(const FLayoutState& S, int32 Child)
	{
		for (const FExecEdge& Edge : S.ExecEdges)
		{
			const int32 Block = S.BlockOf[Edge.SourceNode];
			if (Edge.TargetNode == Child && !Edge.bTreeEdge && !Edge.bLoop && Block != INDEX_NONE && Block == S.BlockOf[Child]
				&& IsInEarlierSiblingSubtree(S, Edge.SourceNode, Child))
			{
				return true;
			}
		}
		return false;
	}

	/** Places the tree children of one exec node, then recurses. The node itself is already final. */
	void LayoutExecNode(FLayoutState& S, int32 Node)
	{
		const TArray<int32>& ChildEdges = S.ExecChildEdges[Node];
		if (ChildEdges.IsEmpty())
		{
			return;
		}

		float Reserve = 0.f;
		bool bMergeChild = false;
		for (int32 EdgeIndex : ChildEdges)
		{
			const int32 Child = S.ExecEdges[EdgeIndex].TargetNode;
			if (S.P.bPlaceInputs)
			{
				LayoutInputsOf(S, Child);
				// Shared getters sit left of their first consumer even in stacked mode, so that room is always held.
				if (!IsMergedFromEarlierSibling(S, Child))
				{
					Reserve = FMath::Max(Reserve, InputTreeWidth(S, Child));
				}
			}
			bMergeChild |= S.IncomingExecCount(Child) >= 2;
		}

		if (S.P.bRouteWires)
		{
			// Later siblings sit below their pin row, so their wires bend on a reroute right after the source (WIRE-001).
			// That reroute drops past the first sibling's row, and the wire swings right of its column, so that room stays clear.
			if (ChildEdges.Num() > 1)
			{
				Reserve += ExecElbowGap(S) - S.P.ExecGapX + FMath::Max(0, ChildEdges.Num() - 2) * KnotColumnStep(S) + ExecDropSwing;
			}
			// Wires merging into a child meet on a reroute just in front of it.
			if (bMergeChild)
			{
				Reserve = FMath::Max(Reserve, ExecElbowGap(S) - S.P.ExecGapX + ExecDropSwing);
			}
		}
		// Siblings share one column so a Branch's True and False chains start aligned.
		const float ColumnX = S.SnapUp(S.Right(Node) + S.P.ExecGapX + Reserve);

		TArray<int32> PlacedNodes;
		for (int32 i = 0; i < ChildEdges.Num(); ++i)
		{
			const FExecEdge& Edge = S.ExecEdges[ChildEdges[i]];
			const int32 Child = Edge.TargetNode;

			// Exact alignment keeps the exec wire straight even when that lands off-grid.
			const float StraightY = S.PinY(Edge.SourcePin) - S.Pin(Edge.TargetPin).Offset.Y;
			S.TranslateInputSubtree(Child, FVector2f(ColumnX, StraightY) - S.Pos[Child]);
			LayoutExecNode(S, Child);

			// A later sibling moves down only as far as the earlier nodes it would otherwise overlap, so a branch
			// stays beside its branch point instead of under everything the first output leads to.
			if (i > 0)
			{
				const float Shift = LaterChainShift(S, Child, PlacedNodes, false);
				if (Shift > 0.f)
				{
					S.TranslateExecSubtree(Child, FVector2f(0.f, S.SnapUp(Shift)));
				}
			}
			GatherExecSubtreeNodes(S, Child, PlacedNodes);
		}
	}

	/** The lowest edge of the exec subtrees, input trees included, of the tree siblings placed before Target. */
	float EarlierSiblingsBottom(const FLayoutState& S, int32 Target)
	{
		float Bottom = -TNumericLimits<float>::Max();
		const int32 Parent = S.ExecParent[Target];
		if (Parent == INDEX_NONE)
		{
			return Bottom;
		}
		for (int32 EdgeIndex : S.ExecChildEdges[Parent])
		{
			const int32 Sibling = S.ExecEdges[EdgeIndex].TargetNode;
			if (Sibling == Target)
			{
				break;
			}
			Bottom = FMath::Max(Bottom, S.ExecSubtreeBounds(Sibling).Bottom);
		}
		return Bottom;
	}

	/** Non-tree exec wires still have to run left to right. Shift targets right until they do. */
	void PushMergeTargetsRight(FLayoutState& S)
	{
		constexpr int32 MaxIterations = 8;
		for (int32 Iteration = 0; Iteration < MaxIterations; ++Iteration)
		{
			bool bChanged = false;
			for (const FExecEdge& Edge : S.ExecEdges)
			{
				// Only merges inside one formatted block; nodes outside every kept block share INDEX_NONE and must not move.
				// An exec wire into a node another block claimed first is left as it lies, even when it runs right to
				// left: a block is laid out from its own root and is not reshaped for another block's wire.
				const int32 Block = S.BlockOf[Edge.SourceNode];
				if (Edge.bLoop || Edge.bTreeEdge || Block == INDEX_NONE || Block != S.BlockOf[Edge.TargetNode])
				{
					continue;
				}
				// Reparenting can turn a cross edge into a back edge; pushing the target would drag its own source along forever.
				if (IsInExecSubtree(S, Edge.SourceNode, Edge.TargetNode))
				{
					continue;
				}
				// The target's column reserves room for its input tree, the same as LayoutExecNode does, and for the
				// merge reroute in front of it: a non-tree edge always joins a pin another wire already reaches.
				const float InputReserve = S.P.bPlaceInputs ? InputTreeWidth(S, Edge.TargetNode) : 0.f;
				// Clamped so a user ExecGapX wider than the reroute room never pulls the target closer than ExecGapX.
				const float MergeReserve = S.P.bRouteWires ? FMath::Max(0.f, ExecElbowGap(S) - S.P.ExecGapX + ExecDropSwing) : 0.f;
				float MinX = S.SnapUp(S.Right(Edge.SourceNode) + S.P.ExecGapX + FMath::Max(InputReserve, MergeReserve));
				// A target hung below an earlier sibling's chain has its input tree under that chain, clear of the source:
				// the inputs only need to clear the tree parent, and the source needs the merge reroute room.
				if (IsInEarlierSiblingSubtree(S, Edge.SourceNode, Edge.TargetNode)
					&& S.InputSubtreeBounds(Edge.TargetNode).Top >= EarlierSiblingsBottom(S, Edge.TargetNode) - KINDA_SMALL_NUMBER)
				{
					MinX = S.SnapUp(FMath::Max(S.Right(Edge.SourceNode) + S.P.ExecGapX + MergeReserve,
						S.Right(S.ExecParent[Edge.TargetNode]) + S.P.ExecGapX + InputReserve));
				}
				if (S.Pos[Edge.TargetNode].X < MinX - KINDA_SMALL_NUMBER)
				{
					S.TranslateExecSubtree(Edge.TargetNode, FVector2f(MinX - S.Pos[Edge.TargetNode].X, 0.f));
					bChanged = true;
				}
			}
			if (!bChanged)
			{
				return;
			}
		}
		S.Notes.Add(TEXT("Merge fix-up hit its iteration limit; some exec wires may still run right to left."));
	}

	/** Spreads a chain's reroutes along the wire. A fan-out reroute shared by several wires keeps the first placement. */
	void PlaceKnotChain(FLayoutState& S, const TArray<int32>& Knots, float SourceX, float SourceY, float TargetX, float TargetY, TArray<bool>& Placed)
	{
		const int32 Count = Knots.Num();
		for (int32 j = 0; j < Count; ++j)
		{
			const int32 Knot = Knots[j];
			// A frozen reroute keeps its snapshot position, so later passes see where it really is. A merge reroute
			// is placed by PlaceMergeKnots, at the pin its wires join.
			if (Placed[Knot] || S.Frozen[Knot] || S.IsMergeKnot(Knot))
			{
				continue;
			}
			Placed[Knot] = true;
			S.HandledKnots[Knot] = true;
			const float T = static_cast<float>(j + 1) / static_cast<float>(Count + 1);
			const float X = S.Snap(FMath::Lerp(SourceX, TargetX, T));
			// First half of the chain stays on the source row, second half on the target row: a clean step.
			const float Y = (j < Count / 2 || Count == 1) ? SourceY : TargetY;
			// A reroute's first pin is its input; the wire arrives there.
			FVector2f InOffset = FVector2f::ZeroVector;
			for (int32 PinIndex : S.Node(Knot).Pins)
			{
				if (!S.Pin(PinIndex).bOutput)
				{
					InOffset = S.Pin(PinIndex).Offset;
					break;
				}
			}
			S.Pos[Knot] = FVector2f(X - InOffset.X, Y - InOffset.Y);
		}
	}
}

void SnapAllMovable(FLayoutState& S)
{
	if (!S.P.bSnapToGrid)
	{
		return;
	}
	for (int32 NodeIndex = 0; NodeIndex < S.Snapshot.Nodes.Num(); ++NodeIndex)
	{
		// A reroute the router owns sits where its wire needs it, off the grid; snapping it would break the match
		// that lets an already routed graph keep its reroutes.
		if (S.IsMovable(NodeIndex) && S.Node(NodeIndex).Kind != EFormatNodeKind::Other && !S.IsDisposable(NodeIndex))
		{
			S.Pos[NodeIndex] = S.SnapPos(S.Pos[NodeIndex]);
		}
	}
}

void LayoutExecChains(FLayoutState& S)
{
	for (const FFormatBlock& Block : S.Blocks)
	{
		if (!S.IsExecLike(Block.Root))
		{
			continue;
		}
		if (S.P.bPlaceInputs)
		{
			LayoutInputsOf(S, Block.Root);
		}
		Private::LayoutExecNode(S, Block.Root);
	}
	Private::PushMergeTargetsRight(S);
}

void PlaceKnots(FLayoutState& S)
{
	// The wire router rebuilds every disposable reroute; this pass spreads the rest along their wires.
	// Edges are visited in source pin and consumer order, so a shared reroute lands deterministically.
	TArray<bool> Placed;
	Placed.Init(false, S.Snapshot.Nodes.Num());
	S.HandledKnots.Init(false, S.Snapshot.Nodes.Num());
	auto RebuiltByRouter = [&S](const TArray<int32>& Knots)
	{
		for (int32 Knot : Knots)
		{
			if (S.IsDisposable(Knot))
			{
				return true;
			}
		}
		return false;
	};
	// Reroutes on a loop edge run right to left and have no even spread to place, so they keep the user's positions;
	// the router plans left to right only and leaves them in place as well.
	for (const FExecEdge& Edge : S.ExecEdges)
	{
		if (Edge.Knots.IsEmpty() || Edge.bLoop || RebuiltByRouter(Edge.Knots))
		{
			continue;
		}
		Private::PlaceKnotChain(S, Edge.Knots,
			S.PinX(Edge.SourcePin), S.PinY(Edge.SourcePin),
			S.PinX(Edge.TargetPin), S.PinY(Edge.TargetPin), Placed);
	}
	// Input edges carry pure sources only. A reroute on a wire from an exec node's data output belongs to no input
	// edge and keeps the user's position when routing is off; with routing on the router rebuilds it.
	for (const FInputEdge& Edge : S.InputEdges)
	{
		if (Edge.Knots.IsEmpty() || RebuiltByRouter(Edge.Knots))
		{
			continue;
		}
		// Data knots align to the consumer pin so the wire arrives straight.
		const float ConsumerY = S.PinY(Edge.ConsumerPin);
		Private::PlaceKnotChain(S, Edge.Knots,
			S.PinX(Edge.SourcePin), ConsumerY,
			S.PinX(Edge.ConsumerPin), ConsumerY, Placed);
	}
	PlaceMergeKnots(S);
}

void PlaceMergeKnots(FLayoutState& S)
{
	if (!S.P.bRouteWires)
	{
		return;
	}
	// Same column the router gives a reroute in front of a pin, on the pin's own row.
	const float ColumnMargin = KnotColumnMargin(S);
	for (int32 Target = 0; Target < S.Snapshot.Nodes.Num(); ++Target)
	{
		if (!S.IsMovable(Target) || !S.IsExecLike(Target) || S.BlockOf[Target] == INDEX_NONE)
		{
			continue;
		}
		// Wires grouped by the pin they reach; a node with several exec inputs gets one reroute per merging pin.
		TMap<int32, TArray<int32>> SourcesByPin;
		for (const FExecEdge& Edge : S.ExecEdges)
		{
			if (Edge.TargetNode == Target && !Edge.bLoop && S.BlockOf[Edge.SourceNode] == S.BlockOf[Target] && !S.Frozen[Edge.SourceNode])
			{
				SourcesByPin.FindOrAdd(Edge.TargetPin).AddUnique(Edge.SourcePin);
			}
		}
		SourcesByPin.KeySort(TLess<int32>());
		for (TPair<int32, TArray<int32>>& Entry : SourcesByPin)
		{
			if (Entry.Value.Num() < 2)
			{
				continue;
			}
			const int32 TargetPin = Entry.Key;
			// The reroute sits on the pin row just left of the target, checked against nothing: with input placement on,
			// LayoutInputsExpanded floors the target's inputs under a merged pin; with it off, inputs stay where the user
			// left them by that setting's own contract, under the reroute included.
			const FVector2f Center(S.SnapDown(S.PinX(TargetPin) - ColumnMargin), S.PinY(TargetPin));
			// Top-left from the measured pin offset, like a routed reroute, so the wire runs straight through the pins.
			const FVector2f TopLeft = S.KnotTopLeftFor(Center);

			// An existing merge reroute feeding this pin, possibly behind pass-through reroutes that are about to go.
			int32 Existing = INDEX_NONE;
			bool bFrozenExisting = false;
			for (int32 Linked : S.Pin(TargetPin).LinkedTo)
			{
				int32 Knot = S.Pin(Linked).OwnerNode;
				for (int32 Depth = 0; Knot != INDEX_NONE && S.Node(Knot).Kind == EFormatNodeKind::Knot && Depth < S.Snapshot.Nodes.Num(); ++Depth)
				{
					if (S.IsMergeKnot(Knot))
					{
						Existing = S.IsMovable(Knot) ? Knot : INDEX_NONE;
						bFrozenExisting = !S.IsMovable(Knot);
						break;
					}
					int32 Upstream = INDEX_NONE;
					for (int32 PinIndex : S.Node(Knot).Pins)
					{
						if (!S.Pin(PinIndex).bOutput && !S.Pin(PinIndex).LinkedTo.IsEmpty())
						{
							Upstream = S.Pin(S.Pin(PinIndex).LinkedTo[0]).OwnerNode;
						}
					}
					Knot = Upstream;
				}
				if (Existing != INDEX_NONE)
				{
					break;
				}
			}
			// A frozen merge reroute keeps feeding the pin as it is; planning a second one would give the target two feeds.
			if (bFrozenExisting)
			{
				continue;
			}
			if (Existing != INDEX_NONE)
			{
				// A reroute that also carries a wire to or from a frozen node stays where it is, so that wire keeps its
				// shape. Its one output wire ends at the target, which this format moves, so the check covers every pin.
				bool bFrozenInput = false;
				for (int32 PinIndex : S.Node(Existing).Pins)
				{
					for (int32 Linked : S.Pin(PinIndex).LinkedTo)
					{
						bFrozenInput |= S.Frozen[S.Pin(Linked).OwnerNode];
					}
				}
				if (!bFrozenInput)
				{
					S.Pos[Existing] = TopLeft;
				}
				S.HandledKnots[Existing] = true;
				continue;
			}
			Entry.Value.Sort();
			FNewMergeKnot Merge;
			Merge.Pos = TopLeft;
			Merge.TargetPin = TargetPin;
			Merge.SourcePins = Entry.Value;
			S.Infos.Add(FString::Printf(TEXT("Joined %d exec wires into '%s' on one reroute."), Merge.SourcePins.Num(), *S.Node(Target).DebugTitle));
			S.NewMergeKnots.Add(MoveTemp(Merge));
			S.NewMergeKnotBlock.Add(S.BlockOf[Target]);
		}
	}
}

} // namespace BlueprintGraphFormatter
