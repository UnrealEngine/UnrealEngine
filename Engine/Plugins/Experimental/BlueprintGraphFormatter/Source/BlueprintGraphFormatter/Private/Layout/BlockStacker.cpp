// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FormatterLayoutState.h"
#include "GraphGeometryProvider.h"
#include "BlueprintGraphFormatterLog.h"

namespace BlueprintGraphFormatter
{
namespace Private
{
	struct FStackUnit
	{
		int32 Block = INDEX_NONE;
		FSlateRect Bounds;
		/**
		 * Top-left of the whole block before formatting, its getters and comment boxes included, used to keep the
		 * user's vertical order inside a category: the order of the blocks as drawn, not of their event nodes alone.
		 */
		FVector2f OriginalTopLeft = FVector2f::ZeroVector;
		bool bHasComment = false;
		EEventCategory Category = EEventCategory::NotAnEvent;
		int32 Rank = 0;
		/** Per spanning comment, outer first: the comment's first block position when this block is in it, else its own. */
		TArray<int32> SortKeys;
		/** Room a spanning comment needs above its first block and below its last. */
		float HeadroomAbove = 0.f;
		float RoomBelow = 0.f;
		FVector2f Delta = FVector2f::ZeroVector;
	};

	/** A comment the editor says contains nodes of several blocks. It belongs to none of them and follows them all. */
	struct FSpanningComment
	{
		int32 Comment = INDEX_NONE;
		TArray<int32> Blocks;
	};

	FSlateRect CommentRect(const FLayoutState& S, int32 Comment)
	{
		if (const FSlateRect* Fitted = S.CommentBounds.Find(Comment))
		{
			return *Fitted;
		}
		return S.Rect(Comment);
	}

	bool RectsOverlap(const FSlateRect& A, const FSlateRect& B)
	{
		return A.Left < B.Right && B.Left < A.Right && A.Top < B.Bottom && B.Top < A.Bottom;
	}

	/** Category first when sorting is on (LAYOUT-009), then the fixed initialization order, then the order the blocks already had. */
	bool UnitLess(const FStackUnit& A, const FStackUnit& B, bool bByCategory)
	{
		if (bByCategory)
		{
			if (A.Category != B.Category)
			{
				return A.Category < B.Category;
			}
			if (A.Rank != B.Rank)
			{
				return A.Rank < B.Rank;
			}
		}
		if (A.OriginalTopLeft.Y != B.OriginalTopLeft.Y)
		{
			return A.OriginalTopLeft.Y < B.OriginalTopLeft.Y;
		}
		if (A.OriginalTopLeft.X != B.OriginalTopLeft.X)
		{
			return A.OriginalTopLeft.X < B.OriginalTopLeft.X;
		}
		return A.Block < B.Block;
	}

	/** Spanning comments as block discovery found them, inner ones first so a nested box is fitted before its parent. */
	void FindSpanningComments(const FLayoutState& S, TArray<FSpanningComment>& Out)
	{
		for (const TPair<int32, TArray<int32>>& Entry : S.SpanningCommentContents)
		{
			if (!S.IsMovable(Entry.Key))
			{
				continue;
			}
			FSpanningComment Spanning;
			Spanning.Comment = Entry.Key;
			for (int32 Inner : Entry.Value)
			{
				if (S.BlockOf[Inner] != INDEX_NONE)
				{
					Spanning.Blocks.AddUnique(S.BlockOf[Inner]);
				}
			}
			if (Spanning.Blocks.Num() > 1)
			{
				Out.Add(MoveTemp(Spanning));
			}
		}
		Out.Sort([](const FSpanningComment& A, const FSpanningComment& B)
		{
			return A.Blocks.Num() != B.Blocks.Num() ? A.Blocks.Num() < B.Blocks.Num() : A.Comment < B.Comment;
		});
	}

	bool IsSubset(const TArray<int32>& Inner, const TArray<int32>& Outer)
	{
		for (int32 Block : Inner)
		{
			if (!Outer.Contains(Block))
			{
				return false;
			}
		}
		return true;
	}

	/** One unit per block with content: its bounds, its comments, and the reroutes the router gave it. */
	void CollectUnits(const FLayoutState& S, TArray<FStackUnit>& Units)
	{
		for (int32 BlockIndex = 0; BlockIndex < S.Blocks.Num(); ++BlockIndex)
		{
			const FFormatBlock& Block = S.Blocks[BlockIndex];
			FStackUnit Unit;
			Unit.Block = BlockIndex;
			Unit.Category = S.Node(Block.Root).EventCategory;
			Unit.Rank = S.Node(Block.Root).EventRank;
			Unit.Bounds = FLayoutState::EmptyRect();
			Unit.OriginalTopLeft = FVector2f(TNumericLimits<float>::Max(), TNumericLimits<float>::Max());
			for (int32 Node : Block.Nodes)
			{
				// Existing reroutes never size a block. The planned knots below do, matched or not, so the
				// block measures the same with or without the reroutes in the graph.
				if (S.IsDisposable(Node))
				{
					continue;
				}
				Unit.Bounds = FLayoutState::Union(Unit.Bounds, S.Rect(Node));
				Unit.OriginalTopLeft.Y = FMath::Min(Unit.OriginalTopLeft.Y, S.Node(Node).Pos.Y);
				Unit.OriginalTopLeft.X = FMath::Min(Unit.OriginalTopLeft.X, S.Node(Node).Pos.X);
			}
			// A reroute between blocks is planned after stacking and belongs to no block's bounds, so a spanning box
			// is sized to the blocks' nodes and never to the wires that later run between them.
			for (int32 RerouteIndex = 0; RerouteIndex < S.NewReroutes.Num(); ++RerouteIndex)
			{
				if (S.NewRerouteBlock[RerouteIndex] != BlockIndex)
				{
					continue;
				}
				for (const FNewRerouteKnot& Knot : S.NewReroutes[RerouteIndex].Knots)
				{
					Unit.Bounds = FLayoutState::Union(Unit.Bounds, S.PlannedKnotRect(Knot.Pos));
				}
			}
			for (int32 MergeIndex = 0; MergeIndex < S.NewMergeKnots.Num(); ++MergeIndex)
			{
				if (S.NewMergeKnotBlock[MergeIndex] == BlockIndex)
				{
					Unit.Bounds = FLayoutState::Union(Unit.Bounds, S.PlannedKnotRect(S.NewMergeKnots[MergeIndex].Pos));
				}
			}
			for (int32 Comment : Block.Comments)
			{
				Unit.Bounds = FLayoutState::Union(Unit.Bounds, CommentRect(S, Comment));
				Unit.OriginalTopLeft.Y = FMath::Min(Unit.OriginalTopLeft.Y, S.Node(Comment).Pos.Y);
				Unit.OriginalTopLeft.X = FMath::Min(Unit.OriginalTopLeft.X, S.Node(Comment).Pos.X);
				Unit.bHasComment = true;
			}
			if (!FLayoutState::IsEmptyRect(Unit.Bounds))
			{
				// A comment bubble hangs above its node or box; whatever sticks out above the block needs room too.
				for (int32 Node : Block.Nodes)
				{
					if (!S.IsDisposable(Node))
					{
						Unit.HeadroomAbove = FMath::Max(Unit.HeadroomAbove, S.Node(Node).BubbleHeight - (S.Rect(Node).Top - Unit.Bounds.Top));
					}
				}
				for (int32 Comment : Block.Comments)
				{
					Unit.HeadroomAbove = FMath::Max(Unit.HeadroomAbove, S.CommentBubbleHeight(Comment) - (CommentRect(S, Comment).Top - Unit.Bounds.Top));
				}
				Units.Add(Unit);
			}
		}
	}

	/** Sorts the blocks into column order; blocks under one spanning comment stay contiguous. */
	void OrderUnits(const FLayoutState& S, const TArray<FSpanningComment>& Spanning, TArray<FStackUnit>& Units)
	{
		// Events inside one category never shuffle between presses.
		const bool bByCategory = S.P.bSortEventsByCategory;
		Units.Sort([bByCategory](const FStackUnit& A, const FStackUnit& B)
		{
			return UnitLess(A, B, bByCategory);
		});

		// Each member of a spanning comment sorts at the comment's first position, otherwise the box would stretch
		// over strangers. Outer comments lead the key so nested boxes nest in the column.
		// Two spanning comments whose blocks interleave are not reshuffled against each other: the keys keep the
		// leading comment together and ReportCommentConflicts names the box that ends up over another comment's blocks.
		for (int32 CommentIndex = Spanning.Num() - 1; CommentIndex >= 0; --CommentIndex)
		{
			const TArray<int32>& Blocks = Spanning[CommentIndex].Blocks;
			int32 FirstIndex = INDEX_NONE;
			for (int32 i = 0; i < Units.Num() && FirstIndex == INDEX_NONE; ++i)
			{
				FirstIndex = Blocks.Contains(Units[i].Block) ? i : INDEX_NONE;
			}
			// A unit of another spanning comment keeps its own index in this key, so two interleaved spanning comments
			// are not untangled against each other; the earlier key wins and the conflict is reported.
			for (int32 i = 0; i < Units.Num(); ++i)
			{
				Units[i].SortKeys.Add(Blocks.Contains(Units[i].Block) ? FirstIndex : i);
			}
		}
		// Spanning boxes are gathered one at a time in index order, each pulling its blocks up to its first block.
		// Two boxes whose blocks interleave are not reshuffled against each other: the first keeps its blocks
		// together and the second's box then also covers what lies between, which ReportCommentConflicts names.
		for (int32 i = 0; i < Units.Num(); ++i)
		{
			Units[i].SortKeys.Add(i);
		}
		Units.StableSort([](const FStackUnit& A, const FStackUnit& B)
		{
			for (int32 k = 0; k < A.SortKeys.Num(); ++k)
			{
				if (A.SortKeys[k] != B.SortKeys[k])
				{
					return A.SortKeys[k] < B.SortKeys[k];
				}
			}
			return false;
		});

		// Each spanning comment needs its own title bar above its first block and padding below its last; nested
		// comments stack those, one level per box.
		for (const FSpanningComment& Comment : Spanning)
		{
			int32 First = INDEX_NONE;
			int32 Last = INDEX_NONE;
			for (int32 i = 0; i < Units.Num(); ++i)
			{
				if (Comment.Blocks.Contains(Units[i].Block))
				{
					First = First == INDEX_NONE ? i : First;
					Last = i;
				}
			}
			if (First == INDEX_NONE)
			{
				continue;
			}
			// The box is as wide as its widest block plus padding once the blocks share a column.
			float Widest = 0.f;
			for (const FStackUnit& Unit : Units)
			{
				if (Comment.Blocks.Contains(Unit.Block))
				{
					Widest = FMath::Max(Widest, Unit.Bounds.Right - Unit.Bounds.Left);
				}
			}
			// The box's title bar and top padding sit above its first block, and its bubble hangs above the box.
			Units[First].HeadroomAbove += S.CommentTitleHeight(Comment.Comment, FittedCommentWidth(S, Comment.Comment, Widest)) + S.P.CommentPaddingTop
				+ S.CommentBubbleHeight(Comment.Comment);
			Units[Last].RoomBelow += S.P.CommentPaddingBottom;
		}
	}

	/** Moves the blocks into one left-aligned column, stepping over nodes that belong to no block. */
	void MoveUnitsIntoColumn(FLayoutState& S, TArray<FStackUnit>& Units)
	{
		// The top block anchors the column. Taking the leftmost of all blocks would let the start position of a
		// block that is not formatted relative to a root (a loose chain, a lone getter) move every other block.
		const float ColumnX = S.Snap(Units[0].Bounds.Left);

		// Nodes that belong to no block stay where they are, so the column steps over them instead of onto them.
		TArray<FSlateRect> Static;
		for (int32 Node = 0; Node < S.Snapshot.Nodes.Num(); ++Node)
		{
			const bool bOwnedComment = S.CommentContents.Contains(Node) || S.SpanningCommentContents.Contains(Node);
			const bool bLoose = S.Node(Node).Kind == EFormatNodeKind::Comment ? !bOwnedComment : S.BlockOf[Node] == INDEX_NONE;
			// Reroutes are invisible to planning; a loose one is not something to step over.
			if (bLoose && S.Node(Node).Kind != EFormatNodeKind::Knot)
			{
				// A loose node's comment bubble hangs above it and is as much an obstacle as the node.
				FSlateRect Obstacle = S.Rect(Node);
				Obstacle.Top -= S.Node(Node).BubbleHeight;
				Static.Add(Obstacle);
			}
		}

		float PreviousBottom = 0.f;
		bool bPreviousHadComment = false;
		for (int32 i = 0; i < Units.Num(); ++i)
		{
			FStackUnit& Unit = Units[i];
			// The left edge is a node or a comment box, both on the grid after the earlier passes: a reroute sits right
			// of its source or just left of a merged pin inside the block, so it never leads the block.
			const float Dx = ColumnX - Unit.Bounds.Left;
			float Dy = 0.f;
			if (i > 0)
			{
				const float Gap = (Unit.bHasComment && bPreviousHadComment) ? S.P.CommentStackGapY : S.P.EventColumnGapY;
				// A whole-grid shift keeps the block's internal alignment and lands its root on the grid; rounding
				// up keeps the block's top, which may sit off-grid, at or below the required gap.
				Dy = S.SnapUp(S.SnapUp(PreviousBottom + Gap + Unit.HeadroomAbove) - Unit.Bounds.Top);
			}
			// The room a spanning comment takes above and below the block is part of what must stay clear.
			const FSlateRect Reserved(Unit.Bounds.Left, Unit.Bounds.Top - Unit.HeadroomAbove, Unit.Bounds.Right, Unit.Bounds.Bottom + Unit.RoomBelow);
			constexpr int32 MaxSteps = 64;
			for (int32 Step = 0; Step < MaxSteps; ++Step)
			{
				const FSlateRect Candidate = Reserved.OffsetBy(FVector2f(Dx, Dy));
				const FSlateRect* Hit = Static.FindByPredicate([&Candidate](const FSlateRect& Other)
				{
					return RectsOverlap(Candidate, Other);
				});
				if (!Hit)
				{
					break;
				}
				Dy = S.SnapUp(S.SnapUp(Hit->Bottom + S.P.EventColumnGapY + Unit.HeadroomAbove) - Unit.Bounds.Top);
			}
			const FSlateRect Placed = Reserved.OffsetBy(FVector2f(Dx, Dy));
			if (Static.ContainsByPredicate([&Placed](const FSlateRect& Other) { return RectsOverlap(Placed, Other); }))
			{
				UE_LOGF(LogBlueprintGraphFormatter, Warning, "Block Stacker: the block of '%ls' still overlaps a node outside every block after %d steps and stays there.", *S.Node(S.Blocks[Unit.Block].Root).DebugTitle, MaxSteps);
			}
			Unit.Delta = FVector2f(Dx, Dy);
			if (!Unit.Delta.IsNearlyZero())
			{
				const FFormatBlock& Block = S.Blocks[Unit.Block];
				for (int32 Node : Block.Nodes)
				{
					S.Pos[Node] += Unit.Delta;
				}
				for (int32 Comment : Block.Comments)
				{
					S.Pos[Comment] += Unit.Delta;
					if (FSlateRect* Fitted = S.CommentBounds.Find(Comment))
					{
						*Fitted = Fitted->OffsetBy(Unit.Delta);
					}
				}
				for (int32 RerouteIndex = 0; RerouteIndex < S.NewReroutes.Num(); ++RerouteIndex)
				{
					if (S.NewRerouteBlock[RerouteIndex] == Unit.Block)
					{
						for (FNewRerouteKnot& Knot : S.NewReroutes[RerouteIndex].Knots)
						{
							Knot.Pos += Unit.Delta;
						}
					}
				}
				for (int32 MergeIndex = 0; MergeIndex < S.NewMergeKnots.Num(); ++MergeIndex)
				{
					if (S.NewMergeKnotBlock[MergeIndex] == Unit.Block)
					{
						S.NewMergeKnots[MergeIndex].Pos += Unit.Delta;
					}
				}
				Unit.Bounds = Unit.Bounds.OffsetBy(Unit.Delta);
			}
			PreviousBottom = Unit.Bounds.Bottom + Unit.RoomBelow;
			bPreviousHadComment = Unit.bHasComment;
		}
	}

	/** Spanning comments follow their blocks: refit around them, inner first so an outer box wraps the fitted inner one. */
	void FollowBlocks(FLayoutState& S, const TArray<FSpanningComment>& Spanning, const TArray<FStackUnit>& Units)
	{
		for (int32 CommentIndex = 0; CommentIndex < Spanning.Num(); ++CommentIndex)
		{
			const FSpanningComment& Comment = Spanning[CommentIndex];
			FSlateRect Content = FLayoutState::EmptyRect();
			const FStackUnit* First = nullptr;
			for (const FStackUnit& Unit : Units)
			{
				if (Comment.Blocks.Contains(Unit.Block))
				{
					Content = FLayoutState::Union(Content, Unit.Bounds);
					First = First ? First : &Unit;
				}
			}
			if (!First)
			{
				continue;
			}
			// A box that is not fitted keeps its size, so it follows the column shift of its first block alone,
			// as a single-block box does in MoveUnitsIntoColumn. Only fitting resizes a box around several blocks.
			if (!S.P.bFitCommentBoxes)
			{
				S.Pos[Comment.Comment] += First->Delta;
				continue;
			}
			for (int32 InnerIndex = 0; InnerIndex < CommentIndex; ++InnerIndex)
			{
				const FSpanningComment& Inner = Spanning[InnerIndex];
				if (IsSubset(Inner.Blocks, Comment.Blocks))
				{
					if (const FSlateRect* InnerBounds = S.CommentBounds.Find(Inner.Comment))
					{
						Content = FLayoutState::Union(Content, *InnerBounds);
					}
				}
			}
			const FSlateRect Fitted = PaddedCommentBounds(S, Comment.Comment, Content);
			S.CommentBounds.Add(Comment.Comment, Fitted);
			S.Pos[Comment.Comment] = FVector2f(Fitted.Left, Fitted.Top);
		}
	}

	/** A frozen block's footprint where it stands now: its nodes and comment boxes, and the bubbles that hang above them. */
	FSlateRect FrozenBlockBounds(const FLayoutState& S, const FFormatBlock& Block)
	{
		FSlateRect Bounds = FLayoutState::EmptyRect();
		for (int32 Node : Block.Nodes)
		{
			FSlateRect Rect = S.Rect(Node);
			Rect.Top -= S.Node(Node).BubbleHeight;
			Bounds = FLayoutState::Union(Bounds, Rect);
		}
		for (int32 Comment : Block.Comments)
		{
			FSlateRect Rect = CommentRect(S, Comment);
			Rect.Top -= S.CommentBubbleHeight(Comment);
			Bounds = FLayoutState::Union(Bounds, Rect);
		}
		return Bounds;
	}

	/** A selected block's footprint before the format, from the snapshot positions. Existing reroutes never size a block. */
	FSlateRect OriginalBlockBounds(const FLayoutState& S, const FFormatBlock& Block)
	{
		FSlateRect Bounds = FLayoutState::EmptyRect();
		for (int32 Node : Block.Nodes)
		{
			if (!S.IsDisposable(Node))
			{
				Bounds = FLayoutState::Union(Bounds, FSlateRect(S.Node(Node).Pos.X, S.Node(Node).Pos.Y, S.Node(Node).Pos.X + S.Node(Node).Size.X, S.Node(Node).Pos.Y + S.Node(Node).Size.Y));
			}
		}
		for (int32 Comment : Block.Comments)
		{
			Bounds = FLayoutState::Union(Bounds, FSlateRect(S.Node(Comment).Pos.X, S.Node(Comment).Pos.Y, S.Node(Comment).Pos.X + S.Node(Comment).Size.X, S.Node(Comment).Pos.Y + S.Node(Comment).Size.Y));
		}
		return Bounds;
	}

	bool SpansOverlap(float LeftA, float RightA, float LeftB, float RightB)
	{
		return LeftA < RightB && LeftB < RightA;
	}

	/** Where a frozen block's own nodes start: its top node or comment box, not a bubble or an existing reroute above it. */
	float FrozenBlockAnchorTop(const FLayoutState& S, const FFormatBlock& Block)
	{
		float Top = TNumericLimits<float>::Max();
		for (int32 Node : Block.Nodes)
		{
			if (S.Node(Node).Kind != EFormatNodeKind::Knot)
			{
				Top = FMath::Min(Top, S.Rect(Node).Top);
			}
		}
		for (int32 Comment : Block.Comments)
		{
			Top = FMath::Min(Top, CommentRect(S, Comment).Top);
		}
		return Top;
	}

	/**
	 * With a selection, a formatted block that reaches into an unselected block below it pushes that block, and every
	 * unselected block under it in the same column, down by one shared offset (LAYOUT-005, LAYOUT-008). Each moves whole,
	 * so its own layout is kept. A block is also pushed when the selected block grew past where it ended before the format
	 * and now comes within the column gap of it. Blocks the user spaced by hand keep their spacing, and a second press
	 * moves nothing. Blocks under one comment box move together with the box, and the pushed blocks step over nodes that
	 * belong to no block, as stacking does.
	 */
	void PushBlocksBelowSelection(FLayoutState& S)
	{
		if (S.FrozenBlocks.IsEmpty())
		{
			return;
		}
		const int32 NumNodes = S.Snapshot.Nodes.Num();
		TArray<int32> FrozenBlockOf;
		FrozenBlockOf.Init(INDEX_NONE, NumNodes);
		for (int32 Index = 0; Index < S.FrozenBlocks.Num(); ++Index)
		{
			for (int32 Node : S.FrozenBlocks[Index].Nodes)
			{
				FrozenBlockOf[Node] = Index;
			}
			for (int32 Comment : S.FrozenBlocks[Index].Comments)
			{
				FrozenBlockOf[Comment] = Index;
			}
		}

		// A frozen comment box that spans several frozen blocks ties them into one group, which moves as one with the box.
		TArray<int32> GroupOf;
		for (int32 Index = 0; Index < S.FrozenBlocks.Num(); ++Index)
		{
			GroupOf.Add(Index);
		}
		TArray<TPair<int32, int32>> GroupComments;
		for (const TPair<int32, TArray<int32>>& Entry : S.SpanningCommentContents)
		{
			if (!S.Frozen[Entry.Key])
			{
				continue;
			}
			int32 Group = INDEX_NONE;
			for (int32 Inner : Entry.Value)
			{
				const int32 Block = FrozenBlockOf[Inner];
				if (Block == INDEX_NONE)
				{
					continue;
				}
				if (Group == INDEX_NONE)
				{
					Group = GroupOf[Block];
					continue;
				}
				const int32 Old = GroupOf[Block];
				for (int32& Other : GroupOf)
				{
					Other = Other == Old ? Group : Other;
				}
			}
			if (Group != INDEX_NONE)
			{
				FrozenBlockOf[Entry.Key] = INDEX_NONE;
				GroupComments.Add(TPair<int32, int32>(Entry.Key, Group));
			}
		}

		// Nodes in no frozen block or group stay where they are, so a pushed block steps over them instead of onto them.
		TSet<int32> GroupCommentNodes;
		for (const TPair<int32, int32>& Entry : GroupComments)
		{
			GroupCommentNodes.Add(Entry.Key);
		}
		TArray<FSlateRect> Static;
		for (int32 Node = 0; Node < NumNodes; ++Node)
		{
			if (S.Frozen[Node] && FrozenBlockOf[Node] == INDEX_NONE && !GroupCommentNodes.Contains(Node) && S.Node(Node).Kind != EFormatNodeKind::Knot)
			{
				FSlateRect Obstacle = S.Rect(Node);
				Obstacle.Top -= S.Node(Node).BubbleHeight;
				Static.Add(Obstacle);
			}
		}

		TArray<FStackUnit> Units;
		CollectUnits(S, Units);
		Units.Sort([](const FStackUnit& A, const FStackUnit& B) { return A.Bounds.Top < B.Bounds.Top; });

		for (const FStackUnit& Unit : Units)
		{
			const FSlateRect Before = OriginalBlockBounds(S, S.Blocks[Unit.Block]);
			const float Bottom = Unit.Bounds.Bottom + Unit.RoomBelow;
			if (FLayoutState::IsEmptyRect(Before))
			{
				continue;
			}
			const bool bGrew = Bottom > Before.Bottom + 0.5f;
			// The column is where the formatted block now stands; the room it left behind is no longer in anyone's way.
			float ColumnLeft = Unit.Bounds.Left;
			float ColumnRight = Unit.Bounds.Right;

			// Frozen blocks whose own nodes start below the selected block, in its column, and that it now reaches into or crowds.
			float Delta = 0.f;
			float FirstTop = TNumericLimits<float>::Max();
			for (const FFormatBlock& FrozenBlock : S.FrozenBlocks)
			{
				const FSlateRect Bounds = FrozenBlockBounds(S, FrozenBlock);
				const float AnchorTop = FrozenBlockAnchorTop(S, FrozenBlock);
				if (FLayoutState::IsEmptyRect(Bounds) || AnchorTop <= Before.Top || !SpansOverlap(ColumnLeft, ColumnRight, Bounds.Left, Bounds.Right))
				{
					continue;
				}
				const float Gap = (Unit.bHasComment && !FrozenBlock.Comments.IsEmpty()) ? S.P.CommentStackGapY : S.P.EventColumnGapY;
				const float Needed = Bottom + Gap - Bounds.Top;
				const bool bReachedInto = Bounds.Top < Bottom - 0.5f;
				if (Needed > 0.5f && (bGrew || bReachedInto))
				{
					Delta = FMath::Max(Delta, Needed);
					FirstTop = FMath::Min(FirstTop, AnchorTop);
				}
			}
			if (Delta <= 0.f)
			{
				continue;
			}

			// That block and every frozen block under it in the column move by the same offset, so their order and spacing are kept.
			// A block joins the column when it overlaps it horizontally, and widens it for the blocks further down.
			TArray<int32> Order;
			TArray<FSlateRect> Bounds;
			for (int32 Index = 0; Index < S.FrozenBlocks.Num(); ++Index)
			{
				Order.Add(Index);
				Bounds.Add(FrozenBlockBounds(S, S.FrozenBlocks[Index]));
			}
			Order.Sort([&Bounds](int32 A, int32 B) { return Bounds[A].Top < Bounds[B].Top; });
			TSet<int32> MovedGroups;
			for (int32 Index : Order)
			{
				const FSlateRect& Rect = Bounds[Index];
				if (FLayoutState::IsEmptyRect(Rect) || FrozenBlockAnchorTop(S, S.FrozenBlocks[Index]) < FirstTop - 0.5f
					|| !SpansOverlap(ColumnLeft, ColumnRight, Rect.Left, Rect.Right))
				{
					continue;
				}
				ColumnLeft = FMath::Min(ColumnLeft, Rect.Left);
				ColumnRight = FMath::Max(ColumnRight, Rect.Right);
				MovedGroups.Add(GroupOf[Index]);
			}

			// What moves: every block of every moved group, and the comment boxes that tie the groups together.
			TArray<FSlateRect> MovedRects;
			TArray<int32> MovedNodes;
			for (int32 Index = 0; Index < S.FrozenBlocks.Num(); ++Index)
			{
				if (MovedGroups.Contains(GroupOf[Index]))
				{
					MovedRects.Add(Bounds[Index]);
					MovedNodes.Append(S.FrozenBlocks[Index].Nodes);
					MovedNodes.Append(S.FrozenBlocks[Index].Comments);
				}
			}
			for (const TPair<int32, int32>& Entry : GroupComments)
			{
				if (MovedGroups.Contains(Entry.Value))
				{
					MovedRects.Add(S.Rect(Entry.Key));
					MovedNodes.Add(Entry.Key);
				}
			}

			// A whole-grid shift keeps every pushed block on the grid it already had. It grows until no moved block lands on a
			// node that stays.
			Delta = S.SnapUp(Delta);
			constexpr int32 MaxSteps = 64;
			for (int32 Step = 0; Step < MaxSteps; ++Step)
			{
				float Clear = Delta;
				for (const FSlateRect& Rect : MovedRects)
				{
					const FSlateRect Candidate = Rect.OffsetBy(FVector2f(0.f, Delta));
					for (const FSlateRect& Other : Static)
					{
						if (RectsOverlap(Candidate, Other))
						{
							Clear = FMath::Max(Clear, S.SnapUp(Other.Bottom + S.P.EventColumnGapY - Rect.Top));
						}
					}
				}
				if (Clear <= Delta)
				{
					break;
				}
				Delta = Clear;
			}

			for (int32 Node : MovedNodes)
			{
				S.Pos[Node].Y += Delta;
				S.Pushed[Node] = true;
			}
			S.Infos.Add(FString::Printf(TEXT("Moved %d node(s) down %.0f units so they clear the formatted block of '%s'."),
				MovedNodes.Num(), Delta, *S.Node(S.Blocks[Unit.Block].Root).DebugTitle));
		}
	}
}

void StackBlocks(FLayoutState& S)
{
	using namespace Private;
	// With a selection, unselected blocks are not stacked. One a selected block reaches into moves down whole instead (LAYOUT-005).
	if (S.Snapshot.bSelectionScope)
	{
		PushBlocksBelowSelection(S);
		return;
	}

	TArray<FStackUnit> Units;
	CollectUnits(S, Units);
	// A lone block has no column to form, so it is not moved at all, and this return is the whole of that rule: the
	// stationary-node check belongs to column forming. A node outside every block stays where the user put it, so
	// the block's exec nodes can meet one; the overlap pass moves input trees and reroutes clear of it, exec nodes stay.
	if (Units.Num() < 2)
	{
		return;
	}
	TArray<FSpanningComment> Spanning;
	FindSpanningComments(S, Spanning);

	// With stacking off the blocks keep their places, but a comment spanning several of them is still refit around them.
	if (S.P.bStackEventBlocks)
	{
		OrderUnits(S, Spanning, Units);
		MoveUnitsIntoColumn(S, Units);
	}
	FollowBlocks(S, Spanning, Units);
}

void ReportCommentConflicts(FLayoutState& S)
{
	using namespace Private;
	auto Contains = [](const FSlateRect& Outer, const FSlateRect& Inner)
	{
		constexpr float Slack = 0.5f;
		return Inner.Left >= Outer.Left - Slack && Inner.Top >= Outer.Top - Slack && Inner.Right <= Outer.Right + Slack && Inner.Bottom <= Outer.Bottom + Slack;
	};

	// Every comment box is compared, frozen ones included: a box outside the selection can still be clipped by a fitted one.
	// A pair is reported when at least one of the two is movable; two frozen boxes are the user's own business.
	// A box that fully contains another is fine; the editor draws nested boxes. Only a partial overlap is reported.
	TArray<int32> Comments;
	for (int32 Node = 0; Node < S.Snapshot.Nodes.Num(); ++Node)
	{
		if (S.Node(Node).Kind == EFormatNodeKind::Comment)
		{
			Comments.Add(Node);
		}
	}

	for (int32 i = 0; i < Comments.Num(); ++i)
	{
		const FSlateRect A = CommentRect(S, Comments[i]);
		for (int32 j = i + 1; j < Comments.Num(); ++j)
		{
			const FSlateRect B = CommentRect(S, Comments[j]);
			if ((S.IsMovable(Comments[i]) || S.IsMovable(Comments[j])) && RectsOverlap(A, B) && !Contains(A, B) && !Contains(B, A))
			{
				S.Notes.Add(FString::Printf(TEXT("Comment boxes '%s' and '%s' overlap: their nodes are interleaved, so neither box can nest in the other."),
					*S.Node(Comments[i]).DebugTitle, *S.Node(Comments[j]).DebugTitle));
			}
		}

		// Nodes that are not the box's own and still sit inside it. A frozen box is not ours to judge.
		if (!S.IsMovable(Comments[i]))
		{
			continue;
		}
		TSet<int32> Own;
		if (const TArray<int32>* Single = S.CommentContents.Find(Comments[i]))
		{
			Own.Append(*Single);
		}
		else if (const TArray<int32>* Spanning = S.SpanningCommentContents.Find(Comments[i]))
		{
			for (int32 Inner : *Spanning)
			{
				if (S.Blocks.IsValidIndex(S.BlockOf[Inner]))
				{
					Own.Append(S.Blocks[S.BlockOf[Inner]].Nodes);
				}
			}
		}
		else
		{
			continue;
		}
		int32 Strangers = 0;
		FString FirstStranger;
		for (int32 Node = 0; Node < S.Snapshot.Nodes.Num(); ++Node)
		{
			if (S.Node(Node).Kind == EFormatNodeKind::Comment || S.Node(Node).Kind == EFormatNodeKind::Knot || S.BlockOf[Node] == INDEX_NONE || Own.Contains(Node))
			{
				continue;
			}
			if (RectsOverlap(A, S.Rect(Node)))
			{
				FirstStranger = Strangers == 0 ? S.Node(Node).DebugTitle : FirstStranger;
				++Strangers;
			}
		}
		if (Strangers > 0)
		{
			S.Notes.Add(FString::Printf(TEXT("Comment box '%s' covers %d node(s) that are not its own, starting with '%s'."), *S.Node(Comments[i]).DebugTitle, Strangers, *FirstStranger));
		}
	}
}

} // namespace BlueprintGraphFormatter
