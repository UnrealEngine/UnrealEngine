// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FormatterLayoutState.h"

namespace BlueprintGraphFormatter
{
namespace Private
{
	/** A group of nodes that moves together when pushed clear of an overlap. */
	struct FMoveUnit
	{
		enum class EKind : uint8
		{
			/** One node, a reroute. */
			Single,
			/** A pure node and the inputs it owns. */
			InputTree,
			/** Every input a consumer owns, as one piece: stacked columns interleave by design and only move together. */
			InputColumns,
		};
		int32 Root = INDEX_NONE;
		EKind Kind = EKind::Single;
		/** For an InputTree unit built from one consumer's input: that input edge, whose reroutes move with the tree. */
		int32 ConsumerEdge = INDEX_NONE;
	};

	bool Overlaps(const FSlateRect& A, const FSlateRect& B)
	{
		return A.Left < B.Right && B.Left < A.Right && A.Top < B.Bottom && B.Top < A.Bottom;
	}

	/** The node's box plus the comment bubble that hangs above it, so a bubble counts as part of the node. */
	FSlateRect RectWithBubble(const FLayoutState& S, int32 Node)
	{
		FSlateRect Rect = S.Rect(Node);
		Rect.Top -= S.Node(Node).BubbleHeight;
		return Rect;
	}

	/** The node and every input it owns, each with the comment bubble that hangs above it. */
	FSlateRect SubtreeBoundsWithBubbles(const FLayoutState& S, int32 Node)
	{
		FSlateRect Bounds = RectWithBubble(S, Node);
		for (int32 EdgeIndex : S.OwnedInputEdges[Node])
		{
			Bounds = FLayoutState::Union(Bounds, SubtreeBoundsWithBubbles(S, S.InputEdges[EdgeIndex].SourceNode));
		}
		return Bounds;
	}

	/** The nodes a unit moves, with their bubbles. Reroutes travel with the unit but are not part of its footprint: the router rebuilds them after this pass. */
	FSlateRect UnitBounds(const FLayoutState& S, const FMoveUnit& Unit)
	{
		switch (Unit.Kind)
		{
		case FMoveUnit::EKind::InputTree:
			return SubtreeBoundsWithBubbles(S, Unit.Root);
		case FMoveUnit::EKind::InputColumns:
		{
			FSlateRect Bounds = FLayoutState::EmptyRect();
			for (int32 EdgeIndex : S.OwnedInputEdges[Unit.Root])
			{
				const int32 Source = S.InputEdges[EdgeIndex].SourceNode;
				Bounds = FLayoutState::Union(Bounds, SubtreeBoundsWithBubbles(S, Source));
			}
			return Bounds;
		}
		default:
			return RectWithBubble(S, Unit.Root);
		}
	}

	void MoveUnit(FLayoutState& S, const FMoveUnit& Unit, const FVector2f& Delta)
	{
		switch (Unit.Kind)
		{
		case FMoveUnit::EKind::InputTree:
		{
			TSet<int32> MovedKnots;
			if (Unit.ConsumerEdge != INDEX_NONE)
			{
				S.TranslateKnots(S.InputEdges[Unit.ConsumerEdge].Knots, Delta, MovedKnots);
			}
			// Only the consumer edge's reroutes travel with the tree. Reroutes on a shared node's output wires (a shared
			// unit has no consumer edge), or on a second wire from the same source, are rebuilt by the router; with
			// routing off the next press re-spreads them, which is the accepted cost of that setting.
			S.TranslateInputSubtree(Unit.Root, Delta, MovedKnots);
			break;
		}
		case FMoveUnit::EKind::InputColumns:
		{
			TSet<int32> MovedKnots;
			for (int32 EdgeIndex : S.OwnedInputEdges[Unit.Root])
			{
				S.TranslateKnots(S.InputEdges[EdgeIndex].Knots, Delta, MovedKnots);
				S.TranslateInputSubtree(S.InputEdges[EdgeIndex].SourceNode, Delta, MovedKnots);
			}
			break;
		}
		default:
			S.TranslateNode(Unit.Root, Delta);
			break;
		}
	}

	/** Every node a unit moves. */
	void GatherUnitNodes(const FLayoutState& S, const FMoveUnit& Unit, TArray<int32>& Out)
	{
		TFunction<void(int32)> AddSubtree = [&S, &Out, &AddSubtree](int32 Node)
		{
			Out.Add(Node);
			for (int32 EdgeIndex : S.OwnedInputEdges[Node])
			{
				AddSubtree(S.InputEdges[EdgeIndex].SourceNode);
			}
		};
		switch (Unit.Kind)
		{
		case FMoveUnit::EKind::InputTree:
			AddSubtree(Unit.Root);
			break;
		case FMoveUnit::EKind::InputColumns:
			for (int32 EdgeIndex : S.OwnedInputEdges[Unit.Root])
			{
				AddSubtree(S.InputEdges[EdgeIndex].SourceNode);
			}
			break;
		default:
			Out.Add(Unit.Root);
			break;
		}
	}

	/**
	 * How far down Unit must move to clear the nodes of Above that it meets, 0 when none meet.
	 * The unit boxes are a first test only: a tree reaches far left of its root, so its box covers empty room.
	 */
	float ShiftBelowNodesOf(const FLayoutState& S, const FMoveUnit& Unit, const FMoveUnit& Above)
	{
		TArray<int32> Own;
		TArray<int32> Others;
		GatherUnitNodes(S, Unit, Own);
		GatherUnitNodes(S, Above, Others);
		float Shift = 0.f;
		for (bool bMoved = true; bMoved; )
		{
			bMoved = false;
			for (int32 OwnNode : Own)
			{
				FSlateRect OwnRect = RectWithBubble(S, OwnNode);
				OwnRect.Top += Shift;
				OwnRect.Bottom += Shift;
				for (int32 OtherNode : Others)
				{
					const FSlateRect OtherRect = RectWithBubble(S, OtherNode);
					if (Overlaps(OwnRect, OtherRect))
					{
						// Snapping can land a hair short of the node; a full step on keeps the search moving.
						const float Needed = S.SnapUp(OtherRect.Bottom + S.P.StackGapY) - (OwnRect.Top - Shift);
						Shift = Needed > Shift ? Needed : Shift + FMath::Max(S.P.GridSize, 1.f);
						OwnRect.Top = RectWithBubble(S, OwnNode).Top + Shift;
						OwnRect.Bottom = RectWithBubble(S, OwnNode).Bottom + Shift;
						bMoved = true;
					}
				}
			}
		}
		return Shift;
	}

	/** The inputs a consumer owns: one piece in stacked mode, one unit per input tree in expanded mode. */
	void AddInputUnits(const FLayoutState& S, int32 Consumer, TArray<FMoveUnit>& Units)
	{
		if (S.OwnedInputEdges[Consumer].IsEmpty())
		{
			return;
		}
		if (S.UsesStackedInputs(Consumer))
		{
			Units.Add({ Consumer, FMoveUnit::EKind::InputColumns });
			return;
		}
		for (int32 EdgeIndex : S.OwnedInputEdges[Consumer])
		{
			Units.Add({ S.InputEdges[EdgeIndex].SourceNode, FMoveUnit::EKind::InputTree, EdgeIndex });
		}
	}

	/** Defined with the exec chain layout. */
	void GatherExecSubtreeNodes(const FLayoutState& S, int32 Node, TArray<int32>& Out);
	float LaterChainShift(const FLayoutState& S, int32 Child, const TArray<int32>& PlacedNodes, bool bCountWires);

	/**
	 * The exec node a unit's inputs belong to, INDEX_NONE for a pure root or a reroute.
	 * A shared input belongs to the topmost consumer whose pin it sits level with.
	 */
	int32 UnitConsumer(const FLayoutState& S, const FMoveUnit& Unit)
	{
		if (Unit.Kind == FMoveUnit::EKind::InputColumns)
		{
			return Unit.Root;
		}
		if (Unit.Kind != FMoveUnit::EKind::InputTree)
		{
			return INDEX_NONE;
		}
		if (Unit.ConsumerEdge != INDEX_NONE)
		{
			return S.InputEdges[Unit.ConsumerEdge].ConsumerNode;
		}
		int32 Topmost = INDEX_NONE;
		float TopmostY = TNumericLimits<float>::Max();
		for (int32 EdgeIndex : S.SharedInputEdges[Unit.Root])
		{
			const FInputEdge& Edge = S.InputEdges[EdgeIndex];
			const float Y = S.PinY(Edge.ConsumerPin);
			if (S.IsExecLike(Edge.ConsumerNode) && (Y < TopmostY - 0.5f || (Y < TopmostY + 0.5f && S.Node(Edge.ConsumerNode).Guid < S.Node(Topmost).Guid)))
			{
				Topmost = Edge.ConsumerNode;
				TopmostY = Y;
			}
		}
		return Topmost;
	}

	/** The row an exec wire runs along into its target, across the input columns between the two nodes. */
	FSlateRect ExecWireRow(const FLayoutState& S, const FExecEdge& Edge)
	{
		const float Y = S.PinY(Edge.TargetPin);
		return FSlateRect(FMath::Min(S.PinX(Edge.SourcePin), S.PinX(Edge.TargetPin)), Y - WireClearance, FMath::Max(S.PinX(Edge.SourcePin), S.PinX(Edge.TargetPin)), Y + WireClearance);
	}

	/** Position of a chain root among the tree children of its exec parent, INDEX_NONE if it is not one. */
	int32 ChainOrder(const FLayoutState& S, int32 Parent, int32 Chain)
	{
		const TArray<int32>& ChildEdges = S.ExecChildEdges[Parent];
		for (int32 i = 0; i < ChildEdges.Num(); ++i)
		{
			if (S.ExecEdges[ChildEdges[i]].TargetNode == Chain)
			{
				return i;
			}
		}
		return INDEX_NONE;
	}

	/**
	 * The chain a collision with an exec node moves: the later output of a Sequence or Branch holding Obstacle.
	 * INDEX_NONE when the obstacle sits in no such chain, so the input tree moves instead.
	 */
	int32 LaterSiblingChain(const FLayoutState& S, int32 Consumer, int32 Obstacle)
	{
		if (!S.P.bLayoutExecChains || Consumer == INDEX_NONE || !S.IsExecLike(Consumer) || !S.IsExecLike(Obstacle))
		{
			return INDEX_NONE;
		}
		const int32 NumNodes = S.Snapshot.Nodes.Num();
		// The consumer and its exec ancestors, the consumer first.
		TArray<int32> Path;
		for (int32 Node = Consumer; Node != INDEX_NONE && Path.Num() <= NumNodes; Node = S.ExecParent[Node])
		{
			Path.Add(Node);
		}
		int32 Chain = Obstacle;
		for (int32 Depth = 0; Chain != INDEX_NONE && Depth < NumNodes; ++Depth)
		{
			const int32 Parent = S.ExecParent[Chain];
			const int32 ParentAt = Path.Find(Parent);
			if (ParentAt != INDEX_NONE)
			{
				// The obstacle is the consumer's own chain or one of its ancestors.
				if (ParentAt == 0 || Path.Contains(Chain))
				{
					return INDEX_NONE;
				}
				const int32 ObstacleOrder = ChainOrder(S, Parent, Chain);
				const int32 ConsumerOrder = ChainOrder(S, Parent, Path[ParentAt - 1]);
				return (ObstacleOrder != INDEX_NONE && ConsumerOrder != INDEX_NONE && ObstacleOrder > ConsumerOrder) ? Chain : INDEX_NONE;
			}
			Chain = Parent;
		}
		return INDEX_NONE;
	}

	/**
	 * Moves a chain and every later chain under the same exec node down by Dy, so their order holds.
	 * Returns false, moving nothing, when a node of them cannot move or would land on a node that stays put.
	 */
	bool MoveChainsDown(FLayoutState& S, int32 Chain, float Dy)
	{
		const int32 Parent = S.ExecParent[Chain];
		const TArray<int32>& ChildEdges = S.ExecChildEdges[Parent];
		TArray<int32> Roots;
		TArray<int32> Moved;
		for (int32 i = ChainOrder(S, Parent, Chain); i < ChildEdges.Num(); ++i)
		{
			Roots.Add(S.ExecEdges[ChildEdges[i]].TargetNode);
			GatherExecSubtreeNodes(S, Roots.Last(), Moved);
		}
		for (int32 Node : Moved)
		{
			if (!S.IsMovable(Node))
			{
				return false;
			}
		}
		const bool bBlocksStayPut = S.Snapshot.bSelectionScope || !S.P.bStackEventBlocks;
		for (int32 Node : Moved)
		{
			FSlateRect Landing = RectWithBubble(S, Node);
			Landing.Top += Dy;
			Landing.Bottom += Dy;
			for (int32 Other = 0; Other < S.Snapshot.Nodes.Num(); ++Other)
			{
				const EFormatNodeKind Kind = S.Node(Other).Kind;
				const bool bStaysPut = S.Frozen[Other] || S.BlockOf[Other] == INDEX_NONE || (bBlocksStayPut && S.BlockOf[Other] != S.BlockOf[Node]);
				if (Kind != EFormatNodeKind::Comment && Kind != EFormatNodeKind::Knot && bStaysPut && !Moved.Contains(Other) && Overlaps(Landing, RectWithBubble(S, Other)))
				{
					return false;
				}
			}
		}
		TSet<int32> MovedKnots;
		for (int32 Root : Roots)
		{
			S.TranslateExecSubtree(Root, FVector2f(0.f, Dy), MovedKnots);
		}
		// The reroutes planned where exec wires merge sit on their target's pin row and follow the target.
		for (FNewMergeKnot& Merge : S.NewMergeKnots)
		{
			if (Moved.Contains(S.Pin(Merge.TargetPin).OwnerNode))
			{
				Merge.Pos.Y += Dy;
			}
		}
		for (int32 Node = 0; Node < S.Snapshot.Nodes.Num(); ++Node)
		{
			if (S.Node(Node).Kind != EFormatNodeKind::Knot || !S.IsMergeKnot(Node) || !S.IsMovable(Node) || MovedKnots.Contains(Node))
			{
				continue;
			}
			bool bFollowsTarget = false;
			for (int32 PinIndex : S.Node(Node).Pins)
			{
				for (int32 Linked : S.Pin(PinIndex).LinkedTo)
				{
					bFollowsTarget |= S.Pin(PinIndex).bOutput && Moved.Contains(S.Pin(Linked).OwnerNode);
				}
			}
			if (bFollowsTarget)
			{
				S.TranslateNode(Node, FVector2f(0.f, Dy));
			}
		}
		return true;
	}

	/**
	 * Moves each later output of a Sequence or Branch below the chains before it, exec wire rows included.
	 * This keeps the exec lines top to bottom without crossings. Returns true when a chain moved.
	 */
	bool SeparateChainsUnder(FLayoutState& S, int32 Node)
	{
		constexpr float MinShift = 0.5f;
		bool bMoved = false;
		TArray<int32> Placed;
		for (int32 i = 0; i < S.ExecChildEdges[Node].Num(); ++i)
		{
			const int32 Child = S.ExecEdges[S.ExecChildEdges[Node][i]].TargetNode;
			bMoved |= SeparateChainsUnder(S, Child);
			if (i > 0)
			{
				const float Shift = LaterChainShift(S, Child, Placed, true);
				bMoved |= Shift > MinShift && MoveChainsDown(S, Child, S.SnapUp(Shift));
			}
			GatherExecSubtreeNodes(S, Child, Placed);
		}
		return bMoved;
	}

	void ResolveBlock(FLayoutState& S, const FFormatBlock& Block)
	{
		// Exec nodes are fixed obstacles. Only input trees and knots move.
		TArray<int32> Obstacles;
		TArray<FMoveUnit> Units;
		for (int32 Node : Block.Nodes)
		{
			const EFormatNodeKind Kind = S.Node(Node).Kind;
			if (S.IsExecLike(Node))
			{
				Obstacles.Add(Node);
				AddInputUnits(S, Node, Units);
			}
			// Reroutes already placed on their wires, or about to be rebuilt by the router, must not be pushed off them.
			else if (Kind == EFormatNodeKind::Knot && !S.IsDisposable(Node) && !(S.HandledKnots.IsValidIndex(Node) && S.HandledKnots[Node]))
			{
				Units.Add({ Node, FMoveUnit::EKind::Single });
			}
		}
		// A shared node moves with its own inputs only. Reroutes on its consumer wires are rebuilt by the router;
		// with routing off the next press re-spreads them along the moved wires.
		for (int32 Shared : Block.SharedPureNodes)
		{
			Units.Add({ Shared, FMoveUnit::EKind::InputTree });
		}
		if (!S.IsExecLike(Block.Root) && S.Node(Block.Root).Kind == EFormatNodeKind::Pure)
		{
			Obstacles.Add(Block.Root);
			AddInputUnits(S, Block.Root, Units);
		}
		// Nodes outside the formatted blocks never move, so a pushed unit must clear them too. When no stacking
		// follows, every node of the other blocks keeps its place as well and counts the same way.
		// Planned merge reroutes are no obstacle here: the input placement already starts a merged node's inputs
		// below its merge reroute, so no input unit sits on one.
		const bool bBlocksStayPut = S.Snapshot.bSelectionScope || !S.P.bStackEventBlocks;
		const int32 ThisBlock = S.BlockOf[Block.Root];
		for (int32 Node = 0; Node < S.Snapshot.Nodes.Num(); ++Node)
		{
			const EFormatNodeKind Kind = S.Node(Node).Kind;
			if (Kind == EFormatNodeKind::Comment || Kind == EFormatNodeKind::Knot)
			{
				continue;
			}
			const bool bOutsideBlocks = S.Frozen[Node] || S.BlockOf[Node] == INDEX_NONE;
			// A node of some other block, pure inputs included, is an obstacle only while the blocks stay put.
			const bool bOtherStillBlock = !bOutsideBlocks && bBlocksStayPut && S.BlockOf[Node] != ThisBlock;
			if (bOutsideBlocks || bOtherStillBlock)
			{
				Obstacles.Add(Node);
			}
		}
		constexpr int32 MaxPasses = 10;
		if (Units.IsEmpty())
		{
			// Only moved input trees can push a chain into another; the exec chain layout already cleared boxes and rows.
			return;
		}

		for (int32 Pass = 0; Pass < MaxPasses; ++Pass)
		{
			// Top-most unit first, by the bounds that move, so pushes only ever cascade downward.
			Units.Sort([&S](const FMoveUnit& A, const FMoveUnit& B)
			{
				const FSlateRect RA = UnitBounds(S, A);
				const FSlateRect RB = UnitBounds(S, B);
				if (RA.Top != RB.Top) return RA.Top < RB.Top;
				if (RA.Left != RB.Left) return RA.Left < RB.Left;
				return S.Node(A.Root).Guid < S.Node(B.Root).Guid;
			});

			bool bMoved = false;
			for (int32 i = 0; i < Units.Num(); ++i)
			{
				FSlateRect Bounds = UnitBounds(S, Units[i]);
				for (int32 Obstacle : Obstacles)
				{
					const FSlateRect Other = RectWithBubble(S, Obstacle);
					if (Overlaps(Bounds, Other))
					{
						// An input tree that runs into a later output stays by its consumer;
						// the later chain moves down instead.
						const int32 LaterChain = LaterSiblingChain(S, UnitConsumer(S, Units[i]), Obstacle);
						if (LaterChain != INDEX_NONE && MoveChainsDown(S, LaterChain, S.SnapUp(Bounds.Bottom + S.P.BranchGapY) - Other.Top))
						{
							bMoved = true;
							continue;
						}
						const float Dy = S.SnapUp(Other.Bottom + S.P.StackGapY) - Bounds.Top;
						MoveUnit(S, Units[i], FVector2f(0.f, Dy));
						Bounds = UnitBounds(S, Units[i]);
						bMoved = true;
					}
				}
				// The exec wire into a later output's chain runs along its row across these columns;
				// the chain moves down until the row clears the tree, as for a node in the way.
				const int32 Consumer = UnitConsumer(S, Units[i]);
				if (Consumer != INDEX_NONE)
				{
					for (const FExecEdge& Edge : S.ExecEdges)
					{
						if (Edge.bLoop || !Edge.bTreeEdge || S.BlockOf[Edge.SourceNode] != S.BlockOf[Block.Root] || !Overlaps(Bounds, ExecWireRow(S, Edge)))
						{
							continue;
						}
						const int32 LaterChain = LaterSiblingChain(S, Consumer, Edge.TargetNode);
						const float Dy = S.SnapUp(Bounds.Bottom + S.P.BranchGapY) - RectWithBubble(S, Edge.TargetNode).Top;
						if (LaterChain != INDEX_NONE && Dy > 0.f && MoveChainsDown(S, LaterChain, Dy))
						{
							bMoved = true;
						}
					}
				}
				for (int32 j = 0; j < i; ++j)
				{
					if (Overlaps(Bounds, UnitBounds(S, Units[j])))
					{
						const float Dy = ShiftBelowNodesOf(S, Units[i], Units[j]);
						if (Dy > 0.f)
						{
							MoveUnit(S, Units[i], FVector2f(0.f, Dy));
							Bounds = UnitBounds(S, Units[i]);
							bMoved = true;
						}
					}
				}
			}
			// With the input trees at rest, the later chains are checked against earlier ones again,
			// since a chain that moved down can now sit across the rows of an earlier chain's wires.
			if (!bMoved && !(S.P.bLayoutExecChains && S.IsExecLike(Block.Root) && SeparateChainsUnder(S, Block.Root)))
			{
				return;
			}
		}
		S.Notes.Add(TEXT("Overlap resolution hit its pass limit; some nodes may still overlap."));
	}
}

void ResolveOverlaps(FLayoutState& S)
{
	if (!S.P.bResolveOverlaps)
	{
		return;
	}
	for (const FFormatBlock& Block : S.Blocks)
	{
		Private::ResolveBlock(S, Block);
	}
}

} // namespace BlueprintGraphFormatter
