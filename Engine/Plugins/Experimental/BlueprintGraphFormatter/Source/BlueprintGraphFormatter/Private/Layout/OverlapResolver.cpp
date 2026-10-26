// Copyright Epic Games, Inc. All Rights Reserved.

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
		if (Units.IsEmpty())
		{
			return;
		}

		constexpr int32 MaxPasses = 10;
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
						const float Dy = S.SnapUp(Other.Bottom + S.P.StackGapY) - Bounds.Top;
						MoveUnit(S, Units[i], FVector2f(0.f, Dy));
						Bounds = UnitBounds(S, Units[i]);
						bMoved = true;
					}
				}
				for (int32 j = 0; j < i; ++j)
				{
					const FSlateRect Other = UnitBounds(S, Units[j]);
					if (Overlaps(Bounds, Other))
					{
						const float Dy = S.SnapUp(Other.Bottom + S.P.StackGapY) - Bounds.Top;
						MoveUnit(S, Units[i], FVector2f(0.f, Dy));
						Bounds = UnitBounds(S, Units[i]);
						bMoved = true;
					}
				}
			}
			if (!bMoved)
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
