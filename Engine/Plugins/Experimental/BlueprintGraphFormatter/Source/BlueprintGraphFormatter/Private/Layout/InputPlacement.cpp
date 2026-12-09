// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FormatterLayoutState.h"

namespace BlueprintGraphFormatter
{
namespace Private
{
	void CollectInputSubtree(const FLayoutState& S, int32 Node, TArray<int32>& Out)
	{
		Out.Add(Node);
		for (int32 EdgeIndex : S.OwnedInputEdges[Node])
		{
			CollectInputSubtree(S, S.InputEdges[EdgeIndex].SourceNode, Out);
		}
	}

	/**
	 * Bubble, title bar and top padding of the comment boxes holding subtree nodes but not the consumer, 0 when
	 * none. A box around both has its title bar above the whole group, not between them. The bubble counts so it is
	 * read above the box instead of behind the node above it.
	 * The title is measured at the width the box will be fitted to, taken from the subtree nodes the box holds, so
	 * the box's current width never enters and a second press computes the same room.
	 */
	/**
	 * Room the comment boxes around a subtree take beyond its nodes, each box measured by Extent. Boxes nested one in
	 * another stack, so their extents add up along the chain; boxes side by side only count the largest.
	 */
	float StackedCommentExtent(const FLayoutState& S, const TArray<int32>& Subtree, TFunctionRef<bool(const TArray<int32>&)> Excluded, TFunctionRef<float(int32)> Extent)
	{
		TArray<int32> Boxes;
		for (const TPair<int32, TArray<int32>>& Comment : S.CommentContents)
		{
			if (Excluded(Comment.Value))
			{
				continue;
			}
			for (int32 Node : Subtree)
			{
				if (Comment.Value.Contains(Node))
				{
					Boxes.Add(Comment.Key);
					break;
				}
			}
		}
		// Inner boxes first; the node index breaks ties so the chain is the same on every press. One chain suffices:
		// the boxes around one input subtree nest, and a box beside the chain only counts by its own extent.
		Boxes.Sort([&S](int32 A, int32 B)
		{
			const int32 CountA = S.CommentContents[A].Num();
			const int32 CountB = S.CommentContents[B].Num();
			return CountA != CountB ? CountA < CountB : A < B;
		});
		float Total = 0.f;
		TArray<int32> Chain;
		for (int32 Box : Boxes)
		{
			bool bEnclosesChain = true;
			for (int32 Inner : Chain)
			{
				for (int32 Node : S.CommentContents[Inner])
				{
					bEnclosesChain &= S.CommentContents[Box].Contains(Node);
				}
			}
			if (bEnclosesChain)
			{
				Total += Extent(Box);
				Chain.Add(Box);
			}
			else
			{
				Total = FMath::Max(Total, Extent(Box));
			}
		}
		return Total;
	}

	float CommentHeadroom(const FLayoutState& S, int32 Root, int32 Consumer)
	{
		TArray<int32> Subtree;
		CollectInputSubtree(S, Root, Subtree);
		return StackedCommentExtent(S, Subtree,
			[Consumer](const TArray<int32>& Contents) { return Contents.Contains(Consumer); },
			[&S, &Subtree](int32 Comment)
			{
				// The title is measured at the width the box will be fitted to, read from the subtree nodes it holds,
				// which are placed by now; the box's current size plays no part, so the next press computes the same.
				FSlateRect Content = FLayoutState::EmptyRect();
				for (int32 Node : Subtree)
				{
					if (S.CommentContents[Comment].Contains(Node) && S.Node(Node).Kind != EFormatNodeKind::Knot)
					{
						Content = FLayoutState::Union(Content, S.Rect(Node));
					}
				}
				const float ContentWidth = FLayoutState::IsEmptyRect(Content) ? 0.f : Content.Right - Content.Left;
				const float BoxWidth = FittedCommentWidth(S, Comment, ContentWidth);
				return S.CommentTitleHeight(Comment, BoxWidth) + S.P.CommentPaddingTop + S.CommentBubbleHeight(Comment);
			});
	}

	/**
	 * Bottom padding of the comment boxes holding PreviousRoot's subtree but neither the consumer nor NextRoot's
	 * subtree, 0 when none. The boxes end below the subtree, so the next input starts below that padding.
	 */
	float CommentFootroom(const FLayoutState& S, int32 PreviousRoot, int32 NextRoot, int32 Consumer)
	{
		TArray<int32> PreviousSubtree;
		CollectInputSubtree(S, PreviousRoot, PreviousSubtree);
		return StackedCommentExtent(S, PreviousSubtree,
			[Consumer, NextRoot](const TArray<int32>& Contents) { return Contents.Contains(Consumer) || Contents.Contains(NextRoot); },
			[&S](int32) { return S.P.CommentPaddingBottom; });
	}

	/** The node a data pin's wire comes from, looking through reroutes. */
	int32 UpstreamNode(const FLayoutState& S, int32 PinIndex)
	{
		int32 Node = S.Pin(PinIndex).OwnerNode;
		for (int32 Depth = 0; S.Node(Node).Kind == EFormatNodeKind::Knot && Depth < S.Snapshot.Nodes.Num(); ++Depth)
		{
			int32 InputPin = INDEX_NONE;
			for (int32 KnotPin : S.Node(Node).Pins)
			{
				if (!S.Pin(KnotPin).bOutput)
				{
					InputPin = KnotPin;
					break;
				}
			}
			if (InputPin == INDEX_NONE || S.Pin(InputPin).LinkedTo.IsEmpty())
			{
				break;
			}
			Node = S.Pin(S.Pin(InputPin).LinkedTo[0]).OwnerNode;
		}
		return Node;
	}

	/** Expanded mode: each input sits left of its consumer, level with the pin it feeds, nested inputs further left. */
	void LayoutInputsExpanded(FLayoutState& S, int32 Consumer)
	{
		const TArray<int32>& Edges = S.OwnedInputEdges[Consumer];
		if (Edges.IsEmpty())
		{
			return;
		}

		// Wires arriving from elsewhere (the exec wire, data from nodes this tree does not own) run across the input area.
		// With routing on, an input stays just below the lowest such row above its own pin; rows below it are routed around.
		struct FForeignRow
		{
			float PinY;
			float Floor;
			bool bExec;
		};
		TArray<FForeignRow> ForeignRows;
		for (int32 PinIndex : S.Node(Consumer).Pins)
		{
			const FFormatPin& Pin = S.Pin(PinIndex);
			if (Pin.bOutput || Pin.bHidden || Pin.LinkedTo.IsEmpty())
			{
				continue;
			}
			// A pin fed by a node this tree owns is ours even when that node already feeds another pin.
			// Every wire on the pin counts, so the order the pin lists them in decides nothing.
			// A second, foreign wire on such a multi-link pin sets no floor: the input stays level with its pin and the
			// router carries the foreign wire around the tree.
			bool bOwnedInput = false;
			for (int32 EdgeIndex : Edges)
			{
				bOwnedInput |= S.InputEdges[EdgeIndex].ConsumerPin == PinIndex;
				for (int32 Linked : Pin.LinkedTo)
				{
					bOwnedInput |= S.InputEdges[EdgeIndex].SourceNode == UpstreamNode(S, Linked);
				}
				if (bOwnedInput)
				{
					break;
				}
			}
			if (!bOwnedInput)
			{
				// A pin where exec wires merge gets a reroute on its row just left of the node, so the tree starts below that.
				float Below = S.P.GridSize * 0.5f;
				if (Pin.bExec && S.IncomingExecCountForPin(PinIndex) >= 2)
				{
					Below = FMath::Max(Below, S.Snapshot.KnotSize.Y - S.Snapshot.KnotPinOffset.Y + WireClearance);
				}
				ForeignRows.Add({ S.PinY(PinIndex), S.PinY(PinIndex) + Below, Pin.bExec });
			}
		}

		float PreviousBottom = -TNumericLimits<float>::Max();
		for (int32 j = 0; j < Edges.Num(); ++j)
		{
			const FInputEdge& Edge = S.InputEdges[Edges[j]];
			const int32 Source = Edge.SourceNode;

			LayoutInputsExpanded(S, Source);

			const float X = S.SnapDown(S.Pos[Consumer].X - S.P.InputGapX - S.Node(Source).Size.X);
			// Exact alignment so the data wire runs straight; the grid holds X only (WIRE-002 over LAYOUT-002).
			float Y = S.PinY(Edge.ConsumerPin) - S.Pin(Edge.SourcePin).Offset.Y;
			const float Footroom = j > 0 ? CommentFootroom(S, S.InputEdges[Edges[j - 1]].SourceNode, Source, Consumer) : 0.f;
			if (j > 0)
			{
				Y = FMath::Max(Y, S.SnapUp(PreviousBottom + Footroom + S.P.StackGapY));
			}
			S.TranslateInputSubtree(Source, FVector2f(X, Y) - S.Pos[Source]);

			// Nested inputs can rise above their own consumer. The whole subtree stays below the previous sibling's
			// subtree and below the floor, with room for a comment box of its own, title bar included, in both cases.
			const float Headroom = CommentHeadroom(S, Source, Consumer);
			float MinTop = j > 0 ? S.SnapUp(PreviousBottom + Footroom + S.P.StackGapY) + Headroom : -TNumericLimits<float>::Max();
			for (const FForeignRow& Foreign : ForeignRows)
			{
				if (!S.P.bRouteWires || Foreign.bExec || Foreign.PinY < S.PinY(Edge.ConsumerPin) - 0.5f)
				{
					MinTop = FMath::Max(MinTop, Foreign.Floor + Headroom);
				}
			}
			const float SubtreeTop = S.InputSubtreeBounds(Source).Top;
			if (SubtreeTop < MinTop)
			{
				S.TranslateInputSubtree(Source, FVector2f(0.f, S.SnapUp(MinTop - SubtreeTop)));
			}
			PreviousBottom = S.InputSubtreeBounds(Source).Bottom;
		}
	}

	void CollectDepthColumns(const FLayoutState& S, int32 Node, int32 Depth, TArray<TArray<int32>>& Columns)
	{
		for (int32 EdgeIndex : S.OwnedInputEdges[Node])
		{
			const int32 Source = S.InputEdges[EdgeIndex].SourceNode;
			if (Columns.Num() < Depth)
			{
				Columns.SetNum(Depth);
			}
			Columns[Depth - 1].Add(Source);
			CollectDepthColumns(S, Source, Depth + 1, Columns);
		}
	}

	/**
	 * Stacked mode: the whole pure dependency tree forms left-aligned columns below and left of the consumer.
	 * Columns are spaced by StackGapY alone; a comment box around a stacked input is fitted afterward, and a box that
	 * then meets another is named by ReportCommentConflicts rather than spaced out here.
	 */
	void LayoutInputsStacked(FLayoutState& S, int32 Consumer)
	{
		TArray<TArray<int32>> Columns;
		CollectDepthColumns(S, Consumer, 1, Columns);
		if (Columns.IsEmpty())
		{
			return;
		}

		const float Top = S.SnapUp(S.Bottom(Consumer) + S.P.StackGapY);
		float PreviousX = S.Pos[Consumer].X;
		for (const TArray<int32>& Column : Columns)
		{
			float MaxWidth = 0.f;
			for (int32 Node : Column)
			{
				MaxWidth = FMath::Max(MaxWidth, S.Node(Node).Size.X);
			}
			const float X = S.SnapDown(PreviousX - S.P.InputGapX - MaxWidth);
			float Y = Top;
			for (int32 Node : Column)
			{
				S.Pos[Node] = FVector2f(X, Y);
				Y = S.SnapUp(Y + S.Node(Node).Size.Y + S.P.StackGapY);
			}
			PreviousX = X;
		}
	}

	/**
	 * A pure node with several consumers sits left of the leftmost one, level with the topmost pin it feeds so that
	 * wire runs straight (WIRE-002); the router carries the other wires to their pins on a bus. When that puts it across a
	 * level exec wire into the leftmost consumer, it hangs under that consumer instead.
	 */
	void PlaceSharedPureNode(FLayoutState& S, int32 Node, int32 Block)
	{
		float MinConsumerX = TNumericLimits<float>::Max();
		float Y = TNumericLimits<float>::Max();
		bool bFound = false;
		for (int32 EdgeIndex : S.SharedInputEdges[Node])
		{
			const FInputEdge& Edge = S.InputEdges[EdgeIndex];
			if (S.BlockOf[Edge.ConsumerNode] != Block)
			{
				continue;
			}
			bFound = true;
			MinConsumerX = FMath::Min(MinConsumerX, S.Pos[Edge.ConsumerNode].X);
			Y = FMath::Min(Y, S.PinY(Edge.ConsumerPin) - S.Pin(Edge.SourcePin).Offset.Y);
		}
		if (!bFound)
		{
			return;
		}

		LayoutInputsOf(S, Node);

		const float X = S.SnapDown(MinConsumerX - SharedInputGapX(S) - S.Node(Node).Size.X);
		S.TranslateInputSubtree(Node, FVector2f(X, Y) - S.Pos[Node]);

		// Level with its topmost pin, the node can land on the exec row, across a level exec wire into its leftmost
		// consumer (WIRE-003). It then hangs under that consumer, still left of it, and its wires rise to the pins.
		// Each move is down and the new place is checked again. A sloped exec wire is a curve the router plans around, so only
		// level ones are checked. The bubble above the node counts as part of it.
		// Of consumers stacked in the leftmost column, the top one is the one whose row the node can sit on: it is level with the
		// topmost pin it feeds.
		int32 Leftmost = INDEX_NONE;
		for (int32 EdgeIndex : S.SharedInputEdges[Node])
		{
			const int32 Consumer = S.InputEdges[EdgeIndex].ConsumerNode;
			if (S.BlockOf[Consumer] == Block && S.Pos[Consumer].X <= MinConsumerX + 0.5f && (Leftmost == INDEX_NONE || S.Pos[Consumer].Y < S.Pos[Leftmost].Y))
			{
				Leftmost = Consumer;
			}
		}
		constexpr int32 MaxSteps = 8;
		for (int32 Step = 0; Step < MaxSteps; ++Step)
		{
			const FSlateRect Body = S.InputSubtreeBounds(Node);
			const float Top = Body.Top - S.Node(Node).BubbleHeight;
			float Below = -TNumericLimits<float>::Max();
			for (const FExecEdge& Edge : S.ExecEdges)
			{
				if (Edge.bLoop || S.BlockOf[Edge.SourceNode] != Block || Edge.TargetNode != Leftmost)
				{
					continue;
				}
				const float FromY = S.PinY(Edge.SourcePin);
				const float ToY = S.PinY(Edge.TargetPin);
				const bool bLevel = FMath::Abs(FromY - ToY) <= S.P.GridSize;
				if (bLevel && Body.Left < S.PinX(Edge.TargetPin) && Body.Right > S.PinX(Edge.SourcePin) && Top <= FMath::Max(FromY, ToY) && Body.Bottom >= FMath::Min(FromY, ToY))
				{
					Below = FMath::Max(Below, S.SnapUp(S.Bottom(Edge.TargetNode) + S.P.StackGapY + S.Node(Node).BubbleHeight));
				}
			}
			if (Below <= Body.Top)
			{
				break;
			}
			S.TranslateInputSubtree(Node, FVector2f(0.f, Below - Body.Top));
		}
	}

	/** The exec node or root a pure node's input chain ends at; a shared node answers itself. */
	int32 InputChainRoot(const FLayoutState& S, int32 Node)
	{
		for (int32 Depth = 0; S.InputOwner[Node] != INDEX_NONE && Depth < S.Snapshot.Nodes.Num(); ++Depth)
		{
			Node = S.InputOwner[Node];
		}
		return Node;
	}

	int32 ExecDepth(const FLayoutState& S, int32 Node)
	{
		int32 Depth = 0;
		for (int32 Parent = S.ExecParent[Node]; Parent != INDEX_NONE && Depth < S.Snapshot.Nodes.Num(); Parent = S.ExecParent[Parent])
		{
			++Depth;
		}
		return Depth;
	}

	/** Width a pure node and the inputs it owns take, as the placement modes would lay them out. */
	float InputChainWidth(const FLayoutState& S, int32 Node)
	{
		if (S.P.bStackedInputs)
		{
			TArray<TArray<int32>> Columns;
			CollectDepthColumns(S, Node, 1, Columns);
			float Width = S.Node(Node).Size.X;
			for (const TArray<int32>& Column : Columns)
			{
				float MaxWidth = 0.f;
				for (int32 Source : Column)
				{
					MaxWidth = FMath::Max(MaxWidth, S.Node(Source).Size.X);
				}
				Width += S.P.InputGapX + MaxWidth;
			}
			return Width;
		}
		float Widest = 0.f;
		for (int32 EdgeIndex : S.OwnedInputEdges[Node])
		{
			Widest = FMath::Max(Widest, S.P.InputGapX + InputChainWidth(S, S.InputEdges[EdgeIndex].SourceNode));
		}
		return S.Node(Node).Size.X + Widest;
	}

	/**
	 * How far left of an exec node the shared pure nodes it is the first consumer of will reach. A shared node sits
	 * left of its leftmost consumer, so the exec gap in front of that consumer has to hold it, or it lands on whatever
	 * sits before (the entry node, for a getter the entry feeds).
	 * Each shared node counts on its own. A shared node that feeds another shared node is placed left of it and can
	 * reach further than the largest single reach; the overlap pass then moves what the reserve did not hold.
	 */
	float SharedInputReach(const FLayoutState& S, int32 ExecNode)
	{
		const int32 Block = S.BlockOf[ExecNode];
		if (!S.Blocks.IsValidIndex(Block))
		{
			return 0.f;
		}
		float Reach = 0.f;
		for (int32 Shared : S.Blocks[Block].SharedPureNodes)
		{
			int32 FirstDepth = TNumericLimits<int32>::Max();
			for (int32 EdgeIndex : S.SharedInputEdges[Shared])
			{
				const int32 Consumer = S.InputEdges[EdgeIndex].ConsumerNode;
				const int32 Root = InputChainRoot(S, Consumer);
				if (S.BlockOf[Consumer] == Block && S.IsExecLike(Root))
				{
					FirstDepth = FMath::Min(FirstDepth, ExecDepth(S, Root));
				}
			}
			for (int32 EdgeIndex : S.SharedInputEdges[Shared])
			{
				const int32 Consumer = S.InputEdges[EdgeIndex].ConsumerNode;
				if (S.BlockOf[Consumer] != Block || InputChainRoot(S, Consumer) != ExecNode || ExecDepth(S, ExecNode) != FirstDepth)
				{
					continue;
				}
				const float Left = S.Pos[Consumer].X - SharedInputGapX(S) - InputChainWidth(S, Shared);
				Reach = FMath::Max(Reach, S.Pos[ExecNode].X - Left);
			}
		}
		return Reach;
	}
}

void LayoutInputsOf(FLayoutState& S, int32 ConsumerNode)
{
	if (S.UsesStackedInputs(ConsumerNode))
	{
		Private::LayoutInputsStacked(S, ConsumerNode);
	}
	else
	{
		Private::LayoutInputsExpanded(S, ConsumerNode);
	}
}

float InputTreeWidth(const FLayoutState& S, int32 ConsumerNode)
{
	const float SharedReach = Private::SharedInputReach(S, ConsumerNode);
	// Stacked inputs hang below the consumer and take no room in the exec gap before it.
	if (S.UsesStackedInputs(ConsumerNode))
	{
		return SharedReach;
	}
	const FSlateRect Bounds = S.InputSubtreeBounds(ConsumerNode);
	return FMath::Max(SharedReach, FMath::Max(0.f, S.Pos[ConsumerNode].X - Bounds.Left));
}

void PlaceInputs(FLayoutState& S)
{
	if (!S.P.bPlaceInputs)
	{
		return;
	}
	for (int32 BlockIndex = 0; BlockIndex < S.Blocks.Num(); ++BlockIndex)
	{
		const FFormatBlock& Block = S.Blocks[BlockIndex];
		if (S.IsExecLike(Block.Root))
		{
			// The exec pass already placed owned inputs when it was enabled.
			if (!S.P.bLayoutExecChains)
			{
				for (int32 Node : Block.Nodes)
				{
					if (S.IsExecLike(Node))
					{
						LayoutInputsOf(S, Node);
					}
				}
			}
		}
		else
		{
			LayoutInputsOf(S, Block.Root);
		}
		// A shared node reads its consumers' final positions, so one consumed by another shared node waits
		// until that consumer has been placed.
		TArray<int32> Pending = Block.SharedPureNodes;
		while (!Pending.IsEmpty())
		{
			int32 Placed = INDEX_NONE;
			for (int32 Candidate : Pending)
			{
				bool bWaitsOnPending = false;
				for (int32 EdgeIndex : S.SharedInputEdges[Candidate])
				{
					// A consumer moves again when the shared node that owns it, at any depth, is placed.
					int32 Owner = S.InputEdges[EdgeIndex].ConsumerNode;
					for (int32 Depth = 0; Owner != INDEX_NONE && Depth < S.Snapshot.Nodes.Num(); ++Depth)
					{
						if (Owner != Candidate && Pending.Contains(Owner))
						{
							bWaitsOnPending = true;
							break;
						}
						Owner = S.InputOwner[Owner];
					}
					if (bWaitsOnPending)
					{
						break;
					}
				}
				if (!bWaitsOnPending)
				{
					Placed = Candidate;
					break;
				}
			}
			// A cycle among shared nodes has no valid order; take the first and move on.
			if (Placed == INDEX_NONE)
			{
				Placed = Pending[0];
			}
			Private::PlaceSharedPureNode(S, Placed, BlockIndex);
			Pending.Remove(Placed);
		}
	}
}

} // namespace BlueprintGraphFormatter
