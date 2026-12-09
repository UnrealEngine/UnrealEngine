// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FormatterLayoutState.h"
#include "GraphGeometryProvider.h"

namespace BlueprintGraphFormatter
{
namespace Private
{
	/** The first node that is not a pass-through reroute, following the wire on from Pin in the pin's own direction. */
	int32 NodeBeyondReroutes(const FLayoutState& S, int32 Pin)
	{
		int32 Node = S.Pin(Pin).OwnerNode;
		const bool bDownstream = !S.Pin(Pin).bOutput;
		for (int32 Depth = 0; S.Node(Node).Kind == EFormatNodeKind::Knot && !S.IsMergeKnot(Node) && Depth < S.Snapshot.Nodes.Num(); ++Depth)
		{
			int32 Next = INDEX_NONE;
			for (int32 KnotPin : S.Node(Node).Pins)
			{
				if (S.Pin(KnotPin).bOutput == bDownstream && !S.Pin(KnotPin).LinkedTo.IsEmpty())
				{
					Next = S.Pin(S.Pin(KnotPin).LinkedTo[0]).OwnerNode;
				}
			}
			if (Next == INDEX_NONE)
			{
				break;
			}
			Node = Next;
		}
		return Node;
	}

	/**
	 * What a comment's contents measure. Real nodes use their rect. Reroutes never count by their own rect: only the
	 * planned knots do, at the plan's footprint, so the box is the same before and after the reroutes exist.
	 */
	FSlateRect MeasureCommentContents(const FLayoutState& S, const TArray<int32>& Contents)
	{
		FSlateRect Bounds = FLayoutState::EmptyRect();
		for (int32 Node : Contents)
		{
			if (!S.IsDisposable(Node) && S.Node(Node).Kind != EFormatNodeKind::Knot)
			{
				Bounds = FLayoutState::Union(Bounds, S.Rect(Node));
			}
		}
		// Planned reroutes belong to the box when every end of their wires is inside it.
		for (const FNewReroute& Reroute : S.NewReroutes)
		{
			bool bInside = Contents.Contains(S.Pin(Reroute.SourcePin).OwnerNode);
			for (const FNewRerouteKnot& Knot : Reroute.Knots)
			{
				for (int32 Target : Knot.TargetPins)
				{
					bInside &= Contents.Contains(S.Pin(Target).OwnerNode);
				}
			}
			if (!bInside)
			{
				continue;
			}
			for (const FNewRerouteKnot& Knot : Reroute.Knots)
			{
				Bounds = FLayoutState::Union(Bounds, S.PlannedKnotRect(Knot.Pos));
			}
		}
		// The merge pass's reroute sits left of the merged pin, past the box padding when that node is the leftmost content.
		// It counts on the press that plans it and on every later press, when it is a reroute the merge pass has moved.
		for (const FNewMergeKnot& Merge : S.NewMergeKnots)
		{
			bool bInside = Contents.Contains(S.Pin(Merge.TargetPin).OwnerNode);
			for (int32 SourcePin : Merge.SourcePins)
			{
				bInside &= Contents.Contains(S.Pin(SourcePin).OwnerNode);
			}
			if (bInside)
			{
				Bounds = FLayoutState::Union(Bounds, S.PlannedKnotRect(Merge.Pos));
			}
		}
		for (int32 Node = 0; Node < S.Snapshot.Nodes.Num(); ++Node)
		{
			if (!S.IsMergeKnot(Node) || S.IsDisposable(Node))
			{
				continue;
			}
			// Its wires are read through to the real nodes, since a pass-through reroute on them goes on this press.
			bool bInside = true;
			bool bWired = false;
			for (int32 PinIndex : S.Node(Node).Pins)
			{
				for (int32 Linked : S.Pin(PinIndex).LinkedTo)
				{
					bInside &= Contents.Contains(NodeBeyondReroutes(S, Linked));
					bWired = true;
				}
			}
			if (bWired && bInside)
			{
				Bounds = FLayoutState::Union(Bounds, S.Rect(Node));
			}
		}
		return Bounds;
	}

	/**
	 * Adds the nodes of the box's own block that now sit fully inside it. The next press counts them by position,
	 * so this press has to count them too, or the second press would refit the box.
	 * A node of another block inside the box is not the box's own; ReportCommentConflicts reports it.
	 */
	bool AdoptNodesInside(const FLayoutState& S, TArray<int32>& Contents, const FSlateRect& Box)
	{
		const int32 Block = S.BlockOf[Contents[0]];
		bool bAdded = false;
		for (int32 Node : S.Blocks[Block].Nodes)
		{
			if (S.Node(Node).Kind == EFormatNodeKind::Knot || Contents.Contains(Node))
			{
				continue;
			}
			const FSlateRect Rect = S.Rect(Node);
			if (Rect.Left >= Box.Left && Rect.Top >= Box.Top && Rect.Right <= Box.Right && Rect.Bottom <= Box.Bottom)
			{
				Contents.Add(Node);
				bAdded = true;
			}
		}
		// A Get added for an adopted consumer goes in with it, wherever the Get sits.
		for (int32 Node : S.Blocks[Block].Nodes)
		{
			const int32 Consumer = S.Node(Node).GetterConsumer;
			if (Consumer != INDEX_NONE && !Contents.Contains(Node) && Contents.Contains(Consumer))
			{
				// The copy joins only the boxes that hold its consumer, so it is in no box that holds neither,
				// and it adds no nesting between boxes beyond the consumer's own.
				Contents.Add(Node);
				bAdded = true;
			}
		}
		return bAdded;
	}
}

void FitComments(FLayoutState& S)
{
	using namespace Private;
	if (!S.P.bFitCommentBoxes)
	{
		return;
	}

	// A nested comment's contents are a subset of its parent's, so fewer contained nodes first fits the inner
	// comment before the outer one includes it. Two boxes with the same contents go smaller drawn box first, so the
	// inner one is fitted and then enclosed; once fitted the outer box is the larger, so the order holds on the next
	// press. The node index breaks the last tie.
	TArray<int32> Comments;
	S.CommentContents.GetKeys(Comments);
	Comments.Sort([&S](int32 A, int32 B)
	{
		const int32 CountA = S.CommentContents[A].Num();
		const int32 CountB = S.CommentContents[B].Num();
		if (CountA != CountB)
		{
			return CountA < CountB;
		}
		const float AreaA = S.Node(A).Size.X * S.Node(A).Size.Y;
		const float AreaB = S.Node(B).Size.X * S.Node(B).Size.Y;
		return AreaA != AreaB ? AreaA < AreaB : A < B;
	});

	for (int32 Comment : Comments)
	{
		TArray<int32>& Contents = S.CommentContents[Comment];
		FSlateRect Fitted = FLayoutState::EmptyRect();
		// Adoption only adds nodes of one block, so the loop ends once the box encloses no further node.
		for (;;)
		{
			FSlateRect Bounds = MeasureCommentContents(S, Contents);
			// A fitted inner comment counts as content of any comment that contains all of its nodes.
			for (const TPair<int32, FSlateRect>& Inner : S.CommentBounds)
			{
				if (Inner.Key == Comment)
				{
					continue;
				}
				const TArray<int32>& InnerContents = S.CommentContents[Inner.Key];
				bool bSubset = true;
				for (int32 Node : InnerContents)
				{
					if (!Contents.Contains(Node))
					{
						bSubset = false;
						break;
					}
				}
				if (bSubset)
				{
					Bounds = FLayoutState::Union(Bounds, Inner.Value);
				}
			}
			if (FLayoutState::IsEmptyRect(Bounds))
			{
				Fitted = FLayoutState::EmptyRect();
				break;
			}
			Fitted = PaddedCommentBounds(S, Comment, Bounds);
			if (!AdoptNodesInside(S, Contents, Fitted))
			{
				break;
			}
		}
		if (FLayoutState::IsEmptyRect(Fitted))
		{
			continue;
		}
		Contents.Sort();
		S.CommentBounds.Add(Comment, Fitted);
		S.Pos[Comment] = FVector2f(Fitted.Left, Fitted.Top);
	}
}

float FittedCommentWidth(const FLayoutState& S, int32 Comment, float ContentWidth)
{
	// A long title over a narrow group would wrap into a tall bar that covers the row above, so the box widens to
	// the right until the title fits in a few lines, up to a cap.
	constexpr int32 MaxTitleLines = 3;
	constexpr float WidthCap = 1600.f;
	float Width = S.SnapUp(ContentWidth + 2.f * S.P.CommentPaddingX);
	const FFormatNode& Node = S.Node(Comment);
	if (!Node.TitleHeightAtWidth)
	{
		return Width;
	}
	const float MaxTitle = Node.TitleHeightAtWidth(1.0e6f) * MaxTitleLines;
	while (Width < WidthCap && Node.TitleHeightAtWidth(Width) > MaxTitle)
	{
		Width += 4.f * S.P.GridSize;
	}
	return Width;
}

FSlateRect PaddedCommentBounds(const FLayoutState& S, int32 Comment, const FSlateRect& Content)
{
	// Left depends on the content alone; right is the content or the width the title needs. The title wraps at that
	// final width, so its height is taken for that width and not for the box's width in this press.
	const float Left = S.SnapDown(Content.Left - S.P.CommentPaddingX);
	const float Right = FMath::Max(S.SnapUp(Content.Right + S.P.CommentPaddingX), Left + FittedCommentWidth(S, Comment, Content.Right - Content.Left));
	return FSlateRect(
		Left,
		S.SnapDown(Content.Top - S.CommentTitleHeight(Comment, Right - Left) - S.P.CommentPaddingTop),
		Right,
		S.SnapUp(Content.Bottom + S.P.CommentPaddingBottom));
}

} // namespace BlueprintGraphFormatter
