// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FormatterLayoutState.h"

namespace BlueprintGraphFormatter
{
namespace Private
{
	int32 FindKnotPin(const FLayoutState& S, int32 KnotNode, bool bOutput)
	{
		for (int32 PinIndex : S.Node(KnotNode).Pins)
		{
			if (S.Pin(PinIndex).bOutput == bOutput)
			{
				return PinIndex;
			}
		}
		return INDEX_NONE;
	}

	/** Follows a wire forward through reroutes and records one exec edge per real target. */
	void ResolveExecTargets(FLayoutState& S, int32 SourceNode, int32 SourcePin, int32 LinkedPin, TArray<int32>& Knots, TSet<int32>& VisitedKnots)
	{
		const int32 Owner = S.Pin(LinkedPin).OwnerNode;
		if (!S.IsMovable(Owner))
		{
			return;
		}
		if (S.Node(Owner).Kind == EFormatNodeKind::Knot)
		{
			if (VisitedKnots.Contains(Owner))
			{
				return;
			}
			VisitedKnots.Add(Owner);
			Knots.Add(Owner);
			const int32 KnotOut = FindKnotPin(S, Owner, true);
			if (KnotOut != INDEX_NONE)
			{
				for (int32 Next : S.Pin(KnotOut).LinkedTo)
				{
					ResolveExecTargets(S, SourceNode, SourcePin, Next, Knots, VisitedKnots);
				}
			}
			Knots.Pop();
			return;
		}
		if (S.IsExecLike(Owner))
		{
			FExecEdge Edge;
			Edge.SourceNode = SourceNode;
			Edge.SourcePin = SourcePin;
			Edge.TargetNode = Owner;
			Edge.TargetPin = LinkedPin;
			Edge.Knots = Knots;
			S.OutExecEdges[SourceNode].Add(S.ExecEdges.Add(MoveTemp(Edge)));
		}
	}

	void BuildExecEdges(FLayoutState& S)
	{
		for (int32 NodeIndex = 0; NodeIndex < S.Snapshot.Nodes.Num(); ++NodeIndex)
		{
			if (!S.IsMovable(NodeIndex) || !S.IsExecLike(NodeIndex))
			{
				continue;
			}
			for (int32 PinIndex : S.Node(NodeIndex).Pins)
			{
				const FFormatPin& P = S.Pin(PinIndex);
				if (!P.bOutput || !P.bExec || P.bHidden)
				{
					continue;
				}
				// Several wires from one pin fan out in link order; where a node sits now must not decide the layout.
				for (int32 Linked : P.LinkedTo)
				{
					TArray<int32> Knots;
					TSet<int32> Visited;
					ResolveExecTargets(S, NodeIndex, PinIndex, Linked, Knots, Visited);
				}
			}
		}
	}

	void BuildInputEdges(FLayoutState& S)
	{
		for (int32 NodeIndex = 0; NodeIndex < S.Snapshot.Nodes.Num(); ++NodeIndex)
		{
			const EFormatNodeKind Kind = S.Node(NodeIndex).Kind;
			const bool bConsumer = Kind == EFormatNodeKind::Entry || Kind == EFormatNodeKind::Exec || Kind == EFormatNodeKind::Pure;
			if (!S.IsMovable(NodeIndex) || !bConsumer)
			{
				continue;
			}
			for (int32 PinIndex : S.Node(NodeIndex).Pins)
			{
				const FFormatPin& P = S.Pin(PinIndex);
				if (P.bOutput || P.bExec || P.bHidden || P.LinkedTo.IsEmpty())
				{
					continue;
				}
				// A pin can carry several wires (a wildcard or array input). Each one gets an edge. Which wire the pin
				// lists first changes whenever a reroute is rebuilt, so that order must never decide anything.
				TArray<FInputEdge> PinEdges;
				for (int32 Linked : P.LinkedTo)
				{
					TArray<int32> Knots;
					TSet<int32> Visited;
					int32 Upstream = Linked;
					bool bDropped = false;
					while (S.Node(S.Pin(Upstream).OwnerNode).Kind == EFormatNodeKind::Knot)
					{
						const int32 KnotNode = S.Pin(Upstream).OwnerNode;
						if (!S.IsMovable(KnotNode) || Visited.Contains(KnotNode))
						{
							bDropped = true;
							break;
						}
						Visited.Add(KnotNode);
						Knots.Insert(KnotNode, 0);
						const int32 KnotIn = FindKnotPin(S, KnotNode, false);
						if (KnotIn == INDEX_NONE || S.Pin(KnotIn).LinkedTo.IsEmpty())
						{
							bDropped = true;
							break;
						}
						// A data reroute's input takes one link under the K2 schema, so the first link is the only one.
						Upstream = S.Pin(KnotIn).LinkedTo[0];
					}
					if (bDropped)
					{
						continue;
					}
					const int32 Source = S.Pin(Upstream).OwnerNode;
					if (!S.IsMovable(Source) || S.Node(Source).Kind != EFormatNodeKind::Pure)
					{
						continue;
					}
					FInputEdge Edge;
					Edge.ConsumerNode = NodeIndex;
					Edge.ConsumerPin = PinIndex;
					Edge.SourceNode = Source;
					Edge.SourcePin = Upstream;
					Edge.Knots = MoveTemp(Knots);
					PinEdges.Add(MoveTemp(Edge));
				}
				// Real nodes only: source node, then source pin, both fixed by the graph and not by any reroute.
				PinEdges.Sort([](const FInputEdge& A, const FInputEdge& B)
				{
					return A.SourceNode != B.SourceNode ? A.SourceNode < B.SourceNode : A.SourcePin < B.SourcePin;
				});
				for (FInputEdge& Edge : PinEdges)
				{
					S.InputEdges.Add(MoveTemp(Edge));
				}
			}
		}
	}

	bool IsDescendantOf(const FLayoutState& S, int32 Node, int32 Ancestor)
	{
		for (int32 Cur = S.ExecParent[Node]; Cur != INDEX_NONE; Cur = S.ExecParent[Cur])
		{
			if (Cur == Ancestor)
			{
				return true;
			}
		}
		return false;
	}

	void ExecDfs(FLayoutState& S, int32 Node, int32 Block, TSet<int32>& OnPath)
	{
		OnPath.Add(Node);
		for (int32 EdgeIndex : S.OutExecEdges[Node])
		{
			FExecEdge& Edge = S.ExecEdges[EdgeIndex];
			const int32 Target = Edge.TargetNode;
			if (OnPath.Contains(Target))
			{
				Edge.bLoop = true;
				continue;
			}
			// The first block to reach a node keeps it. A later block's wire into it stays a cross-block wire that is
			// laid out by neither block, so it can run right to left; blocks are not reshaped for each other.
			if (S.BlockOf[Target] == INDEX_NONE)
			{
				S.BlockOf[Target] = Block;
				S.ExecParent[Target] = Node;
				Edge.bTreeEdge = true;
				S.ExecChildEdges[Node].Add(EdgeIndex);
				S.Blocks[Block].Nodes.Add(Target);
				ExecDfs(S, Target, Block, OnPath);
			}
		}
		OnPath.Remove(Node);
	}

	/** A merge node hangs off its topmost source so the straightened wire is the one a reader follows first. */
	void ReparentMergesToTopmostSource(FLayoutState& S)
	{
		for (int32 Target = 0; Target < S.Snapshot.Nodes.Num(); ++Target)
		{
			if (S.ExecParent[Target] == INDEX_NONE)
			{
				continue;
			}
			int32 BestEdge = INDEX_NONE;
			int32 BestOrder = TNumericLimits<int32>::Max();
			for (int32 EdgeIndex = 0; EdgeIndex < S.ExecEdges.Num(); ++EdgeIndex)
			{
				const FExecEdge& Edge = S.ExecEdges[EdgeIndex];
				if (Edge.TargetNode != Target || Edge.bLoop || S.BlockOf[Edge.SourceNode] != S.BlockOf[Target])
				{
					continue;
				}
				// The source found first walking the exec pins in order, which is also the one drawn highest.
				const int32 SourceOrder = S.Blocks[S.BlockOf[Target]].Nodes.IndexOfByKey(Edge.SourceNode);
				if (SourceOrder < BestOrder)
				{
					BestOrder = SourceOrder;
					BestEdge = EdgeIndex;
				}
			}
			if (BestEdge == INDEX_NONE || S.ExecEdges[BestEdge].bTreeEdge)
			{
				continue;
			}
			const int32 NewParent = S.ExecEdges[BestEdge].SourceNode;
			if (IsDescendantOf(S, NewParent, Target))
			{
				continue;
			}
			const int32 OldParent = S.ExecParent[Target];
			for (int32 i = 0; i < S.ExecChildEdges[OldParent].Num(); ++i)
			{
				const int32 OldEdge = S.ExecChildEdges[OldParent][i];
				if (S.ExecEdges[OldEdge].TargetNode == Target)
				{
					S.ExecEdges[OldEdge].bTreeEdge = false;
					S.ExecChildEdges[OldParent].RemoveAt(i);
					break;
				}
			}
			S.ExecEdges[BestEdge].bTreeEdge = true;
			S.ExecParent[Target] = NewParent;
			// Keep child edges in source pin order.
			TArray<int32>& Children = S.ExecChildEdges[NewParent];
			Children.Add(BestEdge);
			Children.Sort([&S](int32 A, int32 B)
			{
				const FFormatPin& PA = S.Pin(S.ExecEdges[A].SourcePin);
				const FFormatPin& PB = S.Pin(S.ExecEdges[B].SourcePin);
				if (PA.OrderInDirection != PB.OrderInDirection)
				{
					return PA.OrderInDirection < PB.OrderInDirection;
				}
				return S.ExecEdges[A].TargetNode < S.ExecEdges[B].TargetNode;
			});
		}
	}

	struct FConsumerInfo
	{
		TArray<int32> Edges;
		TSet<int32> DistinctConsumers;
	};

	void ClaimInputs(FLayoutState& S, int32 Consumer, int32 Block, const TArray<FConsumerInfo>& ConsumersOf, const TArray<TArray<int32>>& EdgesByConsumer)
	{
		TSet<int32> SeenSources;
		for (int32 EdgeIndex : EdgesByConsumer[Consumer])
		{
			const int32 Source = S.InputEdges[EdgeIndex].SourceNode;
			if (SeenSources.Contains(Source))
			{
				continue;
			}
			SeenSources.Add(Source);

			const bool bShared = ConsumersOf[Source].DistinctConsumers.Num() > 1;
			const bool bFirstClaim = S.BlockOf[Source] == INDEX_NONE;
			if (bShared)
			{
				if (bFirstClaim)
				{
					S.BlockOf[Source] = Block;
					S.Blocks[Block].Nodes.Add(Source);
					S.Blocks[Block].SharedPureNodes.Add(Source);
					S.SharedInputEdges[Source] = ConsumersOf[Source].Edges;
					ClaimInputs(S, Source, Block, ConsumersOf, EdgesByConsumer);
				}
				continue;
			}
			if (bFirstClaim)
			{
				S.BlockOf[Source] = Block;
				S.InputOwner[Source] = Consumer;
				S.OwnedInputEdges[Consumer].Add(EdgeIndex);
				S.Blocks[Block].Nodes.Add(Source);
				ClaimInputs(S, Source, Block, ConsumersOf, EdgesByConsumer);
			}
		}
	}

	void CollectCommentContents(FLayoutState& S)
	{
		for (int32 CommentIndex = 0; CommentIndex < S.Snapshot.Nodes.Num(); ++CommentIndex)
		{
			const FFormatNode& Comment = S.Node(CommentIndex);
			if (Comment.Kind != EFormatNodeKind::Comment || !Comment.bMovable)
			{
				continue;
			}
			const FSlateRect CommentRect(Comment.Pos.X, Comment.Pos.Y, Comment.Pos.X + Comment.Size.X, Comment.Pos.Y + Comment.Size.Y);
			// Membership comes from the snapshot alone: the editor's contained list and the node rects as they started.
			// Reroutes never count. They sit wherever the user left them and say nothing about which block owns the box.
			TSet<int32> Contents;
			for (int32 Listed : Comment.ContainedNodes)
			{
				if (S.BlockOf[Listed] != INDEX_NONE && S.Node(Listed).Kind != EFormatNodeKind::Knot)
				{
					Contents.Add(Listed);
				}
			}
			// A copy made in this press follows its consumer's block and is not counted by position. Known limit: once it is a real node,
			// a later press counts it like any node, so a copy that sits inside another block's box makes that box span both blocks.
			for (int32 NodeIndex = 0; NodeIndex < S.Snapshot.Nodes.Num(); ++NodeIndex)
			{
				if (S.BlockOf[NodeIndex] == INDEX_NONE || S.Node(NodeIndex).Kind == EFormatNodeKind::Knot || S.Node(NodeIndex).GetterConsumer != INDEX_NONE)
				{
					continue;
				}
				const FFormatNode& N = S.Node(NodeIndex);
				const bool bInside = N.Pos.X >= CommentRect.Left && N.Pos.Y >= CommentRect.Top
					&& N.Pos.X + N.Size.X <= CommentRect.Right && N.Pos.Y + N.Size.Y <= CommentRect.Bottom;
				if (bInside)
				{
					Contents.Add(NodeIndex);
				}
			}
			// A box sized by a script from estimated node sizes can be too short to hold any node in whole, and the
			// editor's contained list is empty until the box is clicked. Such a box takes the nodes whose centers it covers.
			if (Contents.IsEmpty())
			{
				for (int32 NodeIndex = 0; NodeIndex < S.Snapshot.Nodes.Num(); ++NodeIndex)
				{
					if (S.BlockOf[NodeIndex] == INDEX_NONE || S.Node(NodeIndex).Kind == EFormatNodeKind::Knot || S.Node(NodeIndex).GetterConsumer != INDEX_NONE)
					{
						continue;
					}
					const FFormatNode& N = S.Node(NodeIndex);
					const FVector2f Center = N.Pos + N.Size * 0.5f;
					if (Center.X >= CommentRect.Left && Center.X <= CommentRect.Right && Center.Y >= CommentRect.Top && Center.Y <= CommentRect.Bottom)
					{
						Contents.Add(NodeIndex);
					}
				}
			}
			// A Get added for a consumer goes into the boxes that hold the consumer, whatever box its start position lies in.
			for (int32 NodeIndex = 0; NodeIndex < S.Snapshot.Nodes.Num(); ++NodeIndex)
			{
				const int32 Consumer = S.Node(NodeIndex).GetterConsumer;
				if (Consumer != INDEX_NONE && S.BlockOf[NodeIndex] != INDEX_NONE && Contents.Contains(Consumer))
				{
					Contents.Add(NodeIndex);
				}
			}
			if (Contents.IsEmpty())
			{
				continue;
			}
			int32 Block = INDEX_NONE;
			bool bOneBlock = true;
			for (int32 NodeIndex : Contents)
			{
				if (Block == INDEX_NONE)
				{
					Block = S.BlockOf[NodeIndex];
				}
				else if (Block != S.BlockOf[NodeIndex])
				{
					bOneBlock = false;
					break;
				}
			}
			if (!bOneBlock)
			{
				S.Infos.Add(FString::Printf(TEXT("Comment '%s' spans more than one event block; it is not fitted to one but keeps those blocks together when they stack."), *Comment.DebugTitle));
				S.SpanningCommentContents.Add(CommentIndex, Contents.Array());
				continue;
			}
			TArray<int32> Sorted = Contents.Array();
			Sorted.Sort();
			S.CommentContents.Add(CommentIndex, MoveTemp(Sorted));
			S.Blocks[Block].Comments.Add(CommentIndex);
		}
	}
}

void DiscoverBlocks(FLayoutState& S)
{
	using namespace Private;

	BuildExecEdges(S);
	BuildInputEdges(S);

	const int32 NumNodes = S.Snapshot.Nodes.Num();

	// Incoming exec edge counts decide which exec nodes are chain starts.
	TArray<int32> IncomingExec;
	IncomingExec.Init(0, NumNodes);
	for (const FExecEdge& Edge : S.ExecEdges)
	{
		++IncomingExec[Edge.TargetNode];
	}

	auto ByCurrentPosition = [&S](int32 A, int32 B)
	{
		const FVector2f& PA = S.Snapshot.Nodes[A].Pos;
		const FVector2f& PB = S.Snapshot.Nodes[B].Pos;
		if (PA.Y != PB.Y) return PA.Y < PB.Y;
		if (PA.X != PB.X) return PA.X < PB.X;
		return S.Snapshot.Nodes[A].Guid < S.Snapshot.Nodes[B].Guid;
	};

	TArray<int32> Entries;
	TArray<int32> LooseExec;
	for (int32 NodeIndex = 0; NodeIndex < NumNodes; ++NodeIndex)
	{
		if (!S.IsMovable(NodeIndex))
		{
			continue;
		}
		const EFormatNodeKind Kind = S.Node(NodeIndex).Kind;
		if (Kind == EFormatNodeKind::Entry)
		{
			Entries.Add(NodeIndex);
		}
		else if (Kind == EFormatNodeKind::Exec && IncomingExec[NodeIndex] == 0)
		{
			LooseExec.Add(NodeIndex);
		}
	}
	// Event order is the one place the current position decides. Loose chains and pure roots go by node order.
	Entries.Sort(ByCurrentPosition);

	auto StartBlock = [&S](int32 Root)
	{
		FFormatBlock Block;
		Block.Root = Root;
		Block.Nodes.Add(Root);
		const int32 BlockIndex = S.Blocks.Add(MoveTemp(Block));
		S.BlockOf[Root] = BlockIndex;
		return BlockIndex;
	};

	for (int32 Root : Entries)
	{
		if (S.BlockOf[Root] == INDEX_NONE)
		{
			TSet<int32> OnPath;
			ExecDfs(S, Root, StartBlock(Root), OnPath);
		}
	}
	for (int32 Root : LooseExec)
	{
		if (S.BlockOf[Root] == INDEX_NONE)
		{
			TSet<int32> OnPath;
			ExecDfs(S, Root, StartBlock(Root), OnPath);
		}
	}
	// Exec nodes only reachable through a cycle still need a block.
	for (int32 NodeIndex = 0; NodeIndex < NumNodes; ++NodeIndex)
	{
		if (S.IsMovable(NodeIndex) && S.Node(NodeIndex).Kind == EFormatNodeKind::Exec && S.BlockOf[NodeIndex] == INDEX_NONE)
		{
			TSet<int32> OnPath;
			ExecDfs(S, NodeIndex, StartBlock(NodeIndex), OnPath);
		}
	}

	ReparentMergesToTopmostSource(S);

	// Knots on exec wires travel with the block of their edge.
	for (const FExecEdge& Edge : S.ExecEdges)
	{
		const int32 Block = S.BlockOf[Edge.SourceNode];
		for (int32 Knot : Edge.Knots)
		{
			if (S.BlockOf[Knot] == INDEX_NONE && Block != INDEX_NONE)
			{
				S.BlockOf[Knot] = Block;
				S.Blocks[Block].Nodes.Add(Knot);
			}
		}
	}

	// Pure ownership.
	TArray<FConsumerInfo> ConsumersOf;
	ConsumersOf.SetNum(NumNodes);
	TArray<TArray<int32>> EdgesByConsumer;
	EdgesByConsumer.SetNum(NumNodes);
	for (int32 EdgeIndex = 0; EdgeIndex < S.InputEdges.Num(); ++EdgeIndex)
	{
		const FInputEdge& Edge = S.InputEdges[EdgeIndex];
		ConsumersOf[Edge.SourceNode].Edges.Add(EdgeIndex);
		ConsumersOf[Edge.SourceNode].DistinctConsumers.Add(Edge.ConsumerNode);
		EdgesByConsumer[Edge.ConsumerNode].Add(EdgeIndex);
	}
	for (TArray<int32>& Edges : EdgesByConsumer)
	{
		Edges.Sort([&S](int32 A, int32 B)
		{
			const FInputEdge& EdgeA = S.InputEdges[A];
			const FInputEdge& EdgeB = S.InputEdges[B];
			const int32 OrderA = S.Pin(EdgeA.ConsumerPin).OrderInDirection;
			const int32 OrderB = S.Pin(EdgeB.ConsumerPin).OrderInDirection;
			if (OrderA != OrderB)
			{
				return OrderA < OrderB;
			}
			if (EdgeA.ConsumerPin != EdgeB.ConsumerPin)
			{
				return EdgeA.ConsumerPin < EdgeB.ConsumerPin;
			}
			return EdgeA.SourceNode != EdgeB.SourceNode ? EdgeA.SourceNode < EdgeB.SourceNode : EdgeA.SourcePin < EdgeB.SourcePin;
		});
	}

	for (int32 BlockIndex = 0; BlockIndex < S.Blocks.Num(); ++BlockIndex)
	{
		// Nodes array grows while claiming; iterate the exec nodes captured now.
		TArray<int32> ExecNodes = S.Blocks[BlockIndex].Nodes;
		for (int32 Consumer : ExecNodes)
		{
			if (S.IsExecLike(Consumer))
			{
				ClaimInputs(S, Consumer, BlockIndex, ConsumersOf, EdgesByConsumer);
			}
		}
	}

	// Pure nodes nobody movable consumes become roots of their own blocks.
	TArray<int32> PureRoots;
	for (int32 NodeIndex = 0; NodeIndex < NumNodes; ++NodeIndex)
	{
		if (S.IsMovable(NodeIndex) && S.Node(NodeIndex).Kind == EFormatNodeKind::Pure
			&& S.BlockOf[NodeIndex] == INDEX_NONE && ConsumersOf[NodeIndex].Edges.IsEmpty())
		{
			PureRoots.Add(NodeIndex);
		}
	}
	for (int32 Root : PureRoots)
	{
		const int32 BlockIndex = StartBlock(Root);
		ClaimInputs(S, Root, BlockIndex, ConsumersOf, EdgesByConsumer);
	}

	// Knots on data wires travel with the consumer's block.
	for (const FInputEdge& Edge : S.InputEdges)
	{
		const int32 Block = S.BlockOf[Edge.ConsumerNode];
		for (int32 Knot : Edge.Knots)
		{
			if (S.BlockOf[Knot] == INDEX_NONE && Block != INDEX_NONE)
			{
				S.BlockOf[Knot] = Block;
				S.Blocks[Block].Nodes.Add(Knot);
			}
		}
	}

	// Knots on wires that come from an exec node's data output are on no edge the passes above saw.
	// Follow the wire downstream to whatever consumes it and join that block.
	for (int32 NodeIndex = 0; NodeIndex < NumNodes; ++NodeIndex)
	{
		if (S.Node(NodeIndex).Kind != EFormatNodeKind::Knot || S.BlockOf[NodeIndex] != INDEX_NONE || !S.IsMovable(NodeIndex))
		{
			continue;
		}
		int32 Current = NodeIndex;
		TSet<int32> Visited;
		while (Current != INDEX_NONE && S.Node(Current).Kind == EFormatNodeKind::Knot && !Visited.Contains(Current))
		{
			Visited.Add(Current);
			const int32 Out = FindKnotPin(S, Current, true);
			// A fan-out reroute lists its wires in creation order. Follow the lowest real node so that order decides nothing.
			int32 Next = INDEX_NONE;
			if (Out != INDEX_NONE)
			{
				for (int32 Linked : S.Pin(Out).LinkedTo)
				{
					const int32 Owner = S.Pin(Linked).OwnerNode;
					const bool bOwnerIsKnot = S.Node(Owner).Kind == EFormatNodeKind::Knot;
					const bool bNextIsKnot = Next != INDEX_NONE && S.Node(Next).Kind == EFormatNodeKind::Knot;
					if (Next == INDEX_NONE || (bNextIsKnot && !bOwnerIsKnot) || (bNextIsKnot == bOwnerIsKnot && Owner < Next))
					{
						Next = Owner;
					}
				}
			}
			Current = Next;
		}
		if (Current != INDEX_NONE && S.BlockOf[Current] != INDEX_NONE)
		{
			S.BlockOf[NodeIndex] = S.BlockOf[Current];
			S.Blocks[S.BlockOf[Current]].Nodes.Add(NodeIndex);
		}
	}

	CollectCommentContents(S);
}

void RestrictToSelectedBlocks(FLayoutState& S)
{
	if (!S.Snapshot.bSelectionScope)
	{
		return;
	}

	// The scope is nothing selected, one node, or several nodes. A comment box selected on its own selects no block;
	// a box that spans several blocks is in no block's list and such a press formats nothing, by design.
	TArray<FFormatBlock> Kept;
	TArray<int32> NewIndex;
	NewIndex.Init(INDEX_NONE, S.Blocks.Num());
	for (int32 BlockIndex = 0; BlockIndex < S.Blocks.Num(); ++BlockIndex)
	{
		const FFormatBlock& Block = S.Blocks[BlockIndex];
		bool bSelected = false;
		for (int32 Node : Block.Nodes)
		{
			if (S.Node(Node).bSelected) { bSelected = true; break; }
		}
		// A spanning comment is in no block's Comments, so selecting it selects no block; the scope follows nodes.
		for (int32 Comment : Block.Comments)
		{
			if (S.Node(Comment).bSelected) { bSelected = true; break; }
		}
		if (bSelected)
		{
			NewIndex[BlockIndex] = Kept.Add(Block);
			continue;
		}
		for (int32 Node : Block.Nodes)
		{
			S.Frozen[Node] = true;
		}
		for (int32 Comment : Block.Comments)
		{
			S.Frozen[Comment] = true;
			S.CommentContents.Remove(Comment);
		}
		S.FrozenBlocks.Add(Block);
	}

	for (int32& Block : S.BlockOf)
	{
		Block = Block == INDEX_NONE ? INDEX_NONE : NewIndex[Block];
	}
	// Nodes in no block at all (stray pure nodes, unattached comments) are left alone as well.
	for (int32 NodeIndex = 0; NodeIndex < S.Snapshot.Nodes.Num(); ++NodeIndex)
	{
		if (S.BlockOf[NodeIndex] == INDEX_NONE && !S.CommentContents.Contains(NodeIndex))
		{
			S.Frozen[NodeIndex] = true;
		}
	}
	// A reroute wired to a node that stays put is frozen with it, so that wire keeps its shape. A chain of reroutes
	// freezes link by link, so the loop runs until no reroute changes.
	for (bool bChanged = true; bChanged;)
	{
		bChanged = false;
		for (int32 NodeIndex = 0; NodeIndex < S.Snapshot.Nodes.Num(); ++NodeIndex)
		{
			if (S.Node(NodeIndex).Kind != EFormatNodeKind::Knot || S.Frozen[NodeIndex])
			{
				continue;
			}
			for (int32 PinIndex : S.Node(NodeIndex).Pins)
			{
				for (int32 Linked : S.Pin(PinIndex).LinkedTo)
				{
					if (S.Frozen[S.Pin(Linked).OwnerNode])
					{
						S.Frozen[NodeIndex] = true;
						bChanged = true;
					}
				}
			}
		}
	}
	S.Blocks = MoveTemp(Kept);
}

} // namespace BlueprintGraphFormatter
