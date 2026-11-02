// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimTree/UAFAnimTreeGraphEditorUtils.h"

#include "AnimNode/UAFAnimTreeEdGraph.h"
#include "AnimNode/UAFAnimTreeEdGraphNode.h"
#include "AnimNode/UAFAnimTreeEdGraphOutputNode.h"
#include "AssetRegistry/AssetData.h"
#include "Containers/Map.h"
#include "Containers/Ticker.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphNode_Comment.h"
#include "EdGraphUtilities.h"
#include "Editor/AssetReferenceFilter.h"
#include "Layout/Margin.h"
#include "Layout/SlateRect.h"
#include "Misc/PackageName.h"
#include "Misc/StringOutputDevice.h"
#include "SGraphNode.h"
#include "SNodePanel.h"
#include "ScopedTransaction.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAFAnimNodeDescFactory.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define LOCTEXT_NAMESPACE "UAFAnimTreeGraphEditorUtils"

namespace UE::UAF::AnimNodeEditor::AnimTreeGraph
{
	using UncookedOnly::AnimTreeGraph::BuildNodesFromDesc;
	using UncookedOnly::AnimTreeGraph::BuildNodesFromDescEx;
	using UncookedOnly::AnimTreeGraph::CanReferenceAsset;
	using UncookedOnly::AnimTreeGraph::CreateNodeForAsset;
	using UncookedOnly::AnimTreeGraph::FUAFAnimNodeDescFactoryBridge;
	using UncookedOnly::AnimTreeGraph::MakeGraphReferenceFilter;
	using UncookedOnly::AnimTreeGraph::SelectNodes;

	namespace Private
	{
		// Clearance left between neighbouring nodes for auto layout
		static constexpr float ColumnGap = 60.0f;
		static constexpr float RowGap = 40.0f;

		// Estimated Node size for autolayout when nodes haven't been rendered
		static constexpr float EstimatedNodeWidth = 320.0f;
		static constexpr float EstimatedNodeHeight = 120.0f;

		// Frames the re-measure pass waits for widgets to turn up before settling for the estimated positions.
		static constexpr int32 MaxRemeasureFrames = 10;

		// Space a new comment leaves around the selected nodes, as the engine's graph editors use
		static constexpr float CommentPadding = 50.0f;

		/**
		 * The selection each graph's document last reported, for wrapping a new comment around it. Kept here because
		 * the panel that owns the selection cannot be found reliably: SGraphEditor::FindGraphEditorForGraph returns the
		 * first live graph editor showing the graph, which need not be the one being used - a second tab, say, or a
		 * diff view of the open asset - and its empty selection put new comments at the mouse.
		 */
		static TMap<TWeakObjectPtr<const UEdGraph>, TArray<TWeakObjectPtr<UEdGraphNode>>> RecordedSelections;

		/** Child nodes feeding Node, in pin order. */
		static void GatherChildNodes(const UEdGraphNode& Node, TArray<UUAFAnimTreeEdGraphNode*>& OutChildren)
		{
			OutChildren.Reset();

			for (const UEdGraphPin* Pin : Node.Pins)
			{
				if (Pin == nullptr || Pin->Direction != EGPD_Input || Pin->LinkedTo.IsEmpty())
				{
					continue;
				}

				if (const UEdGraphPin* LinkedPin = Pin->LinkedTo[0])
				{
					if (UUAFAnimTreeEdGraphNode* ChildNode = Cast<UUAFAnimTreeEdGraphNode>(LinkedPin->GetOwningNodeUnchecked()))
					{
						OutChildren.Add(ChildNode);
					}
				}
			}
		}

		/**
		 * A node's size as it is drawn, or an estimate when it has no widget to measure yet.
		 */
		static FVector2f GetNodeSize(const UEdGraphNode& Node, bool& bOutMeasured)
		{
			if (const TSharedPtr<SGraphNode> NodeWidget = Node.DEPRECATED_NodeWidget.Pin())
			{
				const FVector2f DrawnSize = FVector2f(NodeWidget->GetDesiredSize());

				// A widget that exists but has not been through a Slate prepass yet measures zero.
				if (DrawnSize.X > 0.0f && DrawnSize.Y > 0.0f)
				{
					bOutMeasured = true;
					return DrawnSize;
				}
			}

			bOutMeasured = false;
			return FVector2f(EstimatedNodeWidth, EstimatedNodeHeight);
		}

		/** What the layout worked out about one node before it committed any positions. */
		struct FPlacedNode
		{
			/** Distance from the root, which is the column the node lands in. */
			int32 Depth = 0;

			FVector2f Size = FVector2f::ZeroVector;

			/** False when Size is an estimate, which means the layout is worth running again once the node is drawn. */
			bool bMeasured = false;
		};

		struct FLayoutContext
		{
			TMap<UEdGraphNode*, FPlacedNode> PlacedNodes;
		};

		/**
		 * Places Node's subtree with the top of its band at Top, giving every node in it its Y. Returns the band's height.
		 *
		 * Each child subtree takes a contiguous band of rows sized to the whole subtree, and the next child starts below
		 * all of the previous child's band, so sibling subtrees never interleave. The node itself sits level with the top
		 * of its first child's band, so its first input pin runs straight across to what feeds it.
		 * 
		 */
		static float PlaceSubtree(UEdGraphNode& Node, int32 Depth, float Top, FLayoutContext& Context)
		{
			// A node reachable twice - fan-out is a compile error, but a migrated or pasted graph can contain it - keeps
			// its first placement and adds no height to the second parent's band.
			if (Context.PlacedNodes.Contains(&Node))
			{
				return 0.0f;
			}

			bool bMeasured = false;
			const FVector2f Size = GetNodeSize(Node, bMeasured);
			Context.PlacedNodes.Add(&Node, FPlacedNode{ Depth, Size, bMeasured });

			TArray<UUAFAnimTreeEdGraphNode*> Children;
			GatherChildNodes(Node, Children);

			float ChildrenHeight = 0.0f;
			for (UUAFAnimTreeEdGraphNode* Child : Children)
			{
				const float ChildHeight = PlaceSubtree(*Child, Depth + 1, Top + ChildrenHeight, Context);
				if (ChildHeight > 0.0f)
				{
					ChildrenHeight += ChildHeight + RowGap;
				}
			}
			if (ChildrenHeight > 0.0f)
			{
				// The loop leaves a gap after the last band, which is clearance this band does not need to claim.
				ChildrenHeight -= RowGap;
			}

			Node.Modify();
			Node.NodePosY = FMath::RoundToInt(Top);

			// A node taller than everything feeding it is what sets its band's height, or the next sibling would overlap it.
			return FMath::Max(Size.Y, ChildrenHeight);
		}

		/**
		 * Gives every node its X, with each column's right edges aligned.
		 *
		 * Right edges because that is where the output pin sits, so poses always leave a column from the same line. A
		 * column is as wide as its widest node, which keeps one expanded node from spacing out the whole tree.
		 */
		static void PlaceColumns(const FLayoutContext& Context)
		{
			TMap<int32, float> ColumnWidths;
			int32 MaxDepth = 0;
			for (const TPair<UEdGraphNode*, FPlacedNode>& Placed : Context.PlacedNodes)
			{
				float& ColumnWidth = ColumnWidths.FindOrAdd(Placed.Value.Depth, 0.0f);
				ColumnWidth = FMath::Max(ColumnWidth, Placed.Value.Size.X);
				MaxDepth = FMath::Max(MaxDepth, Placed.Value.Depth);
			}

			// Depth grows leftwards: depth 0 is the root, on the right hand side of the tree.
			TArray<float> ColumnRightEdges;
			ColumnRightEdges.Reserve(MaxDepth + 1);

			float RightEdge = 0.0f;
			for (int32 Depth = 0; Depth <= MaxDepth; ++Depth)
			{
				ColumnRightEdges.Add(RightEdge);
				RightEdge -= ColumnWidths.FindRef(Depth) + ColumnGap;
			}

			for (const TPair<UEdGraphNode*, FPlacedNode>& Placed : Context.PlacedNodes)
			{
				Placed.Key->NodePosX = FMath::RoundToInt(ColumnRightEdges[Placed.Value.Depth] - Placed.Value.Size.X);
			}
		}

		/** Shifts every node the layout pass touched so Root ends up at the given position. */
		static void TranslateLayout(const FLayoutContext& Context, const UEdGraphNode& Root, int32 RootPosX, int32 RootPosY)
		{
			const int32 OffsetX = RootPosX - Root.NodePosX;
			const int32 OffsetY = RootPosY - Root.NodePosY;

			for (const TPair<UEdGraphNode*, FPlacedNode>& Placed : Context.PlacedNodes)
			{
				Placed.Key->NodePosX += OffsetX;
				Placed.Key->NodePosY += OffsetY;
			}
		}

		/** Where Node sits in graph space. A comment is sized by the user rather than by what it shows, so it has no estimate. */
		static FSlateRect GetNodeRect(const UEdGraphNode& Node)
		{
			FVector2f Size = Node.GetSize();
			if (!Node.IsA<UEdGraphNode_Comment>())
			{
				bool bMeasured = false;
				Size = GetNodeSize(Node, bMeasured);
			}

			const FVector2f TopLeft(static_cast<float>(Node.NodePosX), static_cast<float>(Node.NodePosY));
			return FSlateRect(TopLeft, TopLeft + Size);
		}

		/** What a comment box held before a layout ran, which is enough to fit it back around the same nodes afterwards. */
		struct FCommentFit
		{
			TWeakObjectPtr<UEdGraphNode_Comment> Comment;

			/** The nodes inside the comment, which can include smaller comments nested in it. */
			TArray<TWeakObjectPtr<UEdGraphNode>> Contents;

			/** The space the comment left around its contents on each side. The top one is what keeps the title clear. */
			FMargin Margins;
		};

		/** Bounds around every node in Nodes that still exists, or false when none of them does. */
		static bool GetContentBounds(TConstArrayView<TWeakObjectPtr<UEdGraphNode>> Nodes, FSlateRect& OutBounds)
		{
			bool bHasContents = false;
			for (const TWeakObjectPtr<UEdGraphNode>& WeakNode : Nodes)
			{
				if (const UEdGraphNode* Node = WeakNode.Get())
				{
					const FSlateRect NodeRect = GetNodeRect(*Node);
					OutBounds = bHasContents ? OutBounds.Expand(NodeRect) : NodeRect;
					bHasContents = true;
				}
			}

			return bHasContents;
		}

		/**
		 * Records what each comment in Graph contains, by the rule SGraphNodeComment uses to pick the nodes that move with
		 * it: a node is inside when its whole rectangle is. Comments that contain nothing are left out.
		 *
		 * Ordered smallest first, so that a comment nested in another is refitted before the outer one measures it. A
		 * comment only holds comments earlier in that order, or two with the same rectangle would each hold the other.
		 */
		static TArray<FCommentFit> GatherCommentFits(const UEdGraph& Graph)
		{
			TArray<UEdGraphNode_Comment*> Comments;
			for (UEdGraphNode* Node : Graph.Nodes)
			{
				if (UEdGraphNode_Comment* Comment = Cast<UEdGraphNode_Comment>(Node))
				{
					Comments.Add(Comment);
				}
			}

			Comments.StableSort([](const UEdGraphNode_Comment& A, const UEdGraphNode_Comment& B)
				{
					return static_cast<int64>(A.NodeWidth) * A.NodeHeight < static_cast<int64>(B.NodeWidth) * B.NodeHeight;
				});

			TArray<FCommentFit> Fits;
			for (int32 CommentIndex = 0; CommentIndex < Comments.Num(); ++CommentIndex)
			{
				UEdGraphNode_Comment* Comment = Comments[CommentIndex];
				const FSlateRect CommentRect = GetNodeRect(*Comment);

				FCommentFit Fit;
				Fit.Comment = Comment;

				for (UEdGraphNode* Node : Graph.Nodes)
				{
					if (Node != nullptr && !Node->IsA<UEdGraphNode_Comment>() && FSlateRect::IsRectangleContained(CommentRect, GetNodeRect(*Node)))
					{
						Fit.Contents.Add(Node);
					}
				}

				for (int32 InnerIndex = 0; InnerIndex < CommentIndex; ++InnerIndex)
				{
					if (FSlateRect::IsRectangleContained(CommentRect, GetNodeRect(*Comments[InnerIndex])))
					{
						Fit.Contents.Add(Comments[InnerIndex]);
					}
				}

				FSlateRect ContentBounds;
				if (GetContentBounds(Fit.Contents, ContentBounds))
				{
					Fit.Margins = FMargin(
						ContentBounds.Left - CommentRect.Left,
						ContentBounds.Top - CommentRect.Top,
						CommentRect.Right - ContentBounds.Right,
						CommentRect.Bottom - ContentBounds.Bottom);

					Fits.Add(MoveTemp(Fit));
				}
			}

			return Fits;
		}

		/**
		 * Fits each comment back around the nodes it held when GatherCommentFits ran, with the margins it had then.
		 * A comment whose contents did not move comes out where it already was, and is left untouched.
		 */
		static void ApplyCommentFits(TConstArrayView<FCommentFit> Fits)
		{
			for (const FCommentFit& Fit : Fits)
			{
				UEdGraphNode_Comment* Comment = Fit.Comment.Get();
				FSlateRect ContentBounds;
				if (Comment == nullptr || !GetContentBounds(Fit.Contents, ContentBounds))
				{
					continue;
				}

				const int32 PosX = FMath::RoundToInt(ContentBounds.Left - Fit.Margins.Left);
				const int32 PosY = FMath::RoundToInt(ContentBounds.Top - Fit.Margins.Top);
				const int32 Width = FMath::RoundToInt(ContentBounds.Right + Fit.Margins.Right) - PosX;
				const int32 Height = FMath::RoundToInt(ContentBounds.Bottom + Fit.Margins.Bottom) - PosY;

				if (PosX == Comment->NodePosX && PosY == Comment->NodePosY && Width == Comment->NodeWidth && Height == Comment->NodeHeight)
				{
					continue;
				}

				Comment->Modify();
				Comment->NodePosX = PosX;
				Comment->NodePosY = PosY;
				Comment->NodeWidth = Width;
				// No notify: SUAFAnimTreeGraphNodeComment picks the new size up itself, where a graph notification would
				// purge every node widget, including the ones whose measurements the layout may still be waiting on.
				Comment->NodeHeight = Height;
			}
		}

		/** Nodes the layout did not place that have to stay together, so they move as one or not at all. */
		struct FNodeBlock
		{
			TArray<UEdGraphNode*> Nodes;

			/** Comments holding nodes of this block and no others, which move with it. */
			TArray<const UEdGraphNode_Comment*> Comments;

			/**
			 * Linked to a node the layout placed, or in a comment with one. Moving it would pull it away from the tree the
			 * layout just arranged, so it stays where it is even if that leaves it covered.
			 */
			bool bAnchored = false;
		};

		/**
		 * Splits the nodes the layout did not place into blocks: nodes linked to one another belong together, and so do
		 * nodes in the same comment, by what the comments held before the layout.
		 */
		static TArray<FNodeBlock> GatherNodeBlocks(const UEdGraph& Graph, const FLayoutContext& Context, TConstArrayView<FCommentFit> CommentFits)
		{
			auto IsPlaced = [&Context](const UEdGraphNode* Node)
				{
					return Context.PlacedNodes.Contains(const_cast<UEdGraphNode*>(Node));
				};

			TArray<UEdGraphNode*> Nodes;
			TMap<const UEdGraphNode*, int32> NodeIndices;
			for (UEdGraphNode* Node : Graph.Nodes)
			{
				if (Node != nullptr && !Node->IsA<UEdGraphNode_Comment>() && !IsPlaced(Node))
				{
					NodeIndices.Add(Node, Nodes.Add(Node));
				}
			}

			// Union-find over Nodes
			TArray<int32> Parents;
			Parents.SetNumUninitialized(Nodes.Num());
			for (int32 Index = 0; Index < Parents.Num(); ++Index)
			{
				Parents[Index] = Index;
			}
			auto FindRoot = [&Parents](int32 Index)
				{
					while (Parents[Index] != Index)
					{
						Parents[Index] = Parents[Parents[Index]];
						Index = Parents[Index];
					}
					return Index;
				};
			auto Join = [&Parents, &FindRoot](int32 A, int32 B)
				{
					Parents[FindRoot(A)] = FindRoot(B);
				};

			TBitArray<> Anchored(false, Nodes.Num());

			for (int32 Index = 0; Index < Nodes.Num(); ++Index)
			{
				for (const UEdGraphPin* Pin : Nodes[Index]->Pins)
				{
					if (Pin == nullptr)
					{
						continue;
					}

					for (const UEdGraphPin* LinkedPin : Pin->LinkedTo)
					{
						const UEdGraphNode* LinkedNode = LinkedPin != nullptr ? LinkedPin->GetOwningNodeUnchecked() : nullptr;
						if (const int32* LinkedIndex = NodeIndices.Find(LinkedNode))
						{
							Join(Index, *LinkedIndex);
						}
						else if (LinkedNode != nullptr && IsPlaced(LinkedNode))
						{
							Anchored[Index] = true;
						}
					}
				}
			}

			// The comments' own contents, without the comments nested in them: a nested comment's nodes are in the outer
			// comment too, since containment is by rectangle
			auto ForEachNodeInComment = [](const FCommentFit& Fit, TFunctionRef<void(const UEdGraphNode&)> Visit)
				{
					for (const TWeakObjectPtr<UEdGraphNode>& WeakNode : Fit.Contents)
					{
						if (const UEdGraphNode* Node = WeakNode.Get(); Node != nullptr && !Node->IsA<UEdGraphNode_Comment>())
						{
							Visit(*Node);
						}
					}
				};

			for (const FCommentFit& Fit : CommentFits)
			{
				int32 FirstIndex = INDEX_NONE;
				bool bHoldsPlacedNode = false;
				ForEachNodeInComment(Fit, [&](const UEdGraphNode& Node)
					{
						if (const int32* NodeIndex = NodeIndices.Find(&Node))
						{
							if (FirstIndex == INDEX_NONE)
							{
								FirstIndex = *NodeIndex;
							}
							else
							{
								Join(*NodeIndex, FirstIndex);
							}
						}
						else if (IsPlaced(&Node))
						{
							bHoldsPlacedNode = true;
						}
					});

				if (bHoldsPlacedNode && FirstIndex != INDEX_NONE)
				{
					Anchored[FirstIndex] = true;
				}
			}

			TArray<FNodeBlock> Blocks;
			TMap<int32, int32> BlockIndexByRoot;
			for (int32 Index = 0; Index < Nodes.Num(); ++Index)
			{
				const int32 Root = FindRoot(Index);
				int32 BlockIndex = INDEX_NONE;
				if (const int32* FoundBlockIndex = BlockIndexByRoot.Find(Root))
				{
					BlockIndex = *FoundBlockIndex;
				}
				else
				{
					BlockIndex = Blocks.AddDefaulted();
					BlockIndexByRoot.Add(Root, BlockIndex);
				}

				Blocks[BlockIndex].Nodes.Add(Nodes[Index]);
				Blocks[BlockIndex].bAnchored |= Anchored[Index];
			}

			// A comment whose nodes all fell in one block moves with it. One holding a placed node anchored its block above.
			for (const FCommentFit& Fit : CommentFits)
			{
				const UEdGraphNode_Comment* Comment = Fit.Comment.Get();
				int32 Root = INDEX_NONE;
				bool bAllInOneBlock = true;
				ForEachNodeInComment(Fit, [&](const UEdGraphNode& Node)
					{
						const int32* NodeIndex = NodeIndices.Find(&Node);
						const int32 NodeRoot = NodeIndex != nullptr ? FindRoot(*NodeIndex) : INDEX_NONE;
						bAllInOneBlock &= NodeRoot != INDEX_NONE && (Root == INDEX_NONE || Root == NodeRoot);
						Root = NodeRoot;
					});

				if (Comment != nullptr && Root != INDEX_NONE && bAllInOneBlock)
				{
					Blocks[BlockIndexByRoot.FindChecked(Root)].Comments.Add(Comment);
				}
			}

			return Blocks;
		}

		/**
		 * Moves nodes the layout did not place - a disconnected node, or a tree of its own - up out from under the ones it
		 * did, so a layout never leaves a node hidden.
		 *
		 * Nodes move in the blocks GatherNodeBlocks makes, each by one distance, so a subtree or a comment group keeps its
		 * shape. A block linked to the laid-out nodes, or sharing a comment with them, stays where it is: it is part of the
		 * tree being arranged, and lifting it on its own would split that tree.
		 *
		 * Only a block that the placed nodes now overlap moves, its comments counted as part of it so that a comment does
		 * not end up holding laid-out nodes; blocks that already overlapped each other are left alone. Each goes straight
		 * up until clear, keeping RowGap from whatever it settles above. The lowest go first, so blocks that were stacked
		 * keep their order.
		 */
		static void MoveCoveredNodes(const UEdGraph& Graph, const FLayoutContext& Context, TConstArrayView<FCommentFit> CommentFits)
		{
			TArray<FSlateRect> PlacedRects;
			PlacedRects.Reserve(Context.PlacedNodes.Num());
			for (const TPair<UEdGraphNode*, FPlacedNode>& Placed : Context.PlacedNodes)
			{
				PlacedRects.Add(GetNodeRect(*Placed.Key));
			}

			auto FindOverlap = [](const FSlateRect& Rect, TConstArrayView<FSlateRect> Others) -> const FSlateRect*
				{
					for (const FSlateRect& Other : Others)
					{
						if (FSlateRect::DoRectanglesIntersect(Rect, Other))
						{
							return &Other;
						}
					}
					return nullptr;
				};

			TArray<FNodeBlock> Blocks = GatherNodeBlocks(Graph, Context, CommentFits);

			// What a moving block has to clear. Its nodes clear every node. Its comments clear the laid-out nodes and the
			// blocks that moved before it, but not nodes that stayed put, since a comment overlapping those is how the
			// graph already looked. Moved blocks join both once they have settled, and not before, or one would make room
			// for where another sat before it moved.
			TArray<FSlateRect> NodeObstacles = PlacedRects;
			TArray<FSlateRect> CommentObstacles = PlacedRects;

			struct FCoveredBlock
			{
				const FNodeBlock* Block = nullptr;
				TArray<FSlateRect> NodeRects;
				TArray<FSlateRect> CommentRects;
				float Bottom = TNumericLimits<float>::Lowest();
			};
			TArray<FCoveredBlock> Covered;

			for (const FNodeBlock& Block : Blocks)
			{
				FCoveredBlock Candidate;
				Candidate.Block = &Block;
				for (const UEdGraphNode* Node : Block.Nodes)
				{
					const FSlateRect& NodeRect = Candidate.NodeRects.Add_GetRef(GetNodeRect(*Node));
					Candidate.Bottom = FMath::Max(Candidate.Bottom, NodeRect.Bottom);
				}
				for (const UEdGraphNode_Comment* Comment : Block.Comments)
				{
					Candidate.CommentRects.Add(GetNodeRect(*Comment));
				}

				const bool bIsCovered = !Block.bAnchored
					&& (Candidate.NodeRects.ContainsByPredicate([&](const FSlateRect& Rect) { return FindOverlap(Rect, PlacedRects) != nullptr; })
						|| Candidate.CommentRects.ContainsByPredicate([&](const FSlateRect& Rect) { return FindOverlap(Rect, PlacedRects) != nullptr; }));

				if (bIsCovered)
				{
					Covered.Add(MoveTemp(Candidate));
				}
				else
				{
					NodeObstacles.Append(Candidate.NodeRects);
				}
			}

			Covered.Sort([](const FCoveredBlock& A, const FCoveredBlock& B) { return A.Bottom > B.Bottom; });

			for (const FCoveredBlock& Entry : Covered)
			{
				// Each step lifts the block so that one of its rectangles clears one obstacle, and it never comes back down,
				// so this ends within one step per pair of them.
				float Lift = 0.0f;
				for (;;)
				{
					const FSlateRect* Blocker = nullptr;
					float BlockedBottom = 0.0f;
					auto FindBlocker = [&](TConstArrayView<FSlateRect> Rects, TConstArrayView<FSlateRect> Obstacles)
						{
							for (const FSlateRect& Rect : Rects)
							{
								const FSlateRect Lifted = Rect.OffsetBy(FVector2f(0.0f, Lift));
								if (const FSlateRect* Overlap = FindOverlap(Lifted, Obstacles))
								{
									Blocker = Overlap;
									BlockedBottom = Lifted.Bottom;
									return true;
								}
							}
							return false;
						};

					if (!FindBlocker(Entry.NodeRects, NodeObstacles) && !FindBlocker(Entry.CommentRects, CommentObstacles))
					{
						break;
					}

					Lift += Blocker->Top - RowGap - BlockedBottom;
				}

				// The same whole number of units for every node keeps the block's shape. Rounded down, which is up, so the
				// gap above the blocker is never eaten into. The comments follow when ApplyCommentFits refits them.
				const int32 Delta = FMath::FloorToInt(Lift);
				for (UEdGraphNode* Node : Entry.Block->Nodes)
				{
					Node->Modify();
					Node->NodePosY += Delta;

					const FSlateRect MovedRect = GetNodeRect(*Node);
					NodeObstacles.Add(MovedRect);
					CommentObstacles.Add(MovedRect);
				}
			}
		}

		/** What a layout does after placing the subtree, carried from the first pass into the re-measure passes. */
		struct FLayoutFollowUp
		{
			/** What the comments held before the first pass, since by later passes the nodes have moved out from under them. */
			TArray<FCommentFit> CommentFits;

			/** Whether to move nodes outside the subtree out from under it. */
			bool bMoveCoveredNodes = false;
		};

		/**
		 * Arranges everything feeding Root, leaving Root itself where it is, then moves any nodes it covered and refits
		 * the comments, as FollowUp asks. Covered nodes move first, so a comment holding one follows it.
		 *
		 * @return true if every node placed could be measured, false if any of them had to be estimated.
		 * 
		 * TODO: AutoLayout code needs to be refactored and cleaned up:
		 *  issues:
		 *     the way nodes without sizes are handled is not great
		 *     delayed retriggering of layout doesn't transact, so might not be easily undoable
		 *     it's generally messy generated code
		 * 
		 */
		static bool LayoutFrom(UEdGraphNode& Root, const FLayoutFollowUp& FollowUp)
		{
			const int32 RootPosX = Root.NodePosX;
			const int32 RootPosY = Root.NodePosY;

			FLayoutContext Context;
			PlaceSubtree(Root, 0, /*Top*/ 0.0f, Context);
			PlaceColumns(Context);
			TranslateLayout(Context, Root, RootPosX, RootPosY);

			const UEdGraph* Graph = Root.GetGraph();
			if (FollowUp.bMoveCoveredNodes && Graph != nullptr)
			{
				MoveCoveredNodes(*Graph, Context, FollowUp.CommentFits);
			}

			ApplyCommentFits(FollowUp.CommentFits);

			for (const TPair<UEdGraphNode*, FPlacedNode>& Placed : Context.PlacedNodes)
			{
				if (!Placed.Value.bMeasured)
				{
					return false;
				}
			}

			return true;
		}

		/**
		 * Runs the layout again on later frames, until the nodes it placed have been drawn and can be measured.
		 *
		 * A node the caller has only just created has no widget yet, so the first pass can do no better than estimate
		 * its size. Widgets appear a frame after the graph is notified and Slate takes another to measure them, so this
		 * keeps retrying and settles for the estimated positions if they never turn up. No notify is needed once they
		 * move: SNodePanel reads node positions afresh every time it arranges.
		 */
		static void ScheduleRemeasuredLayout(UEdGraphNode& Root, FLayoutFollowUp FollowUp)
		{
			// todo: look into using a widget specific ticker that only ticks on widget visibility
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
				[WeakRoot = TWeakObjectPtr<UEdGraphNode>(&Root), FollowUp = MoveTemp(FollowUp), FramesLeft = MaxRemeasureFrames](float) mutable
				{
					UEdGraphNode* RootNode = WeakRoot.Get();
					if (RootNode == nullptr || RootNode->GetGraph() == nullptr)
					{
						return false;
					}

					--FramesLeft;
					return !LayoutFrom(*RootNode, FollowUp) && FramesLeft > 0;
				}));
		}

		/** Lays out from Root, and again on later frames if some of the nodes could not be measured yet. */
		static void RunLayout(UEdGraphNode& Root, FLayoutFollowUp FollowUp)
		{
			if (!LayoutFrom(Root, FollowUp))
			{
				ScheduleRemeasuredLayout(Root, MoveTemp(FollowUp));
			}
		}

		/** Parses PastedText as an FUAFAnimNodeDescEx, as the details panel writes it when copying that property. */
		static bool TryParseDescEx(const FString& PastedText, FUAFAnimNodeDescEx& OutDescEx)
		{
			// Struct text is parenthesised. Checking first keeps ImportText from logging about obviously wrong input.
			const FString Trimmed = PastedText.TrimStartAndEnd();
			if (!Trimmed.StartsWith(TEXT("(")))
			{
				return false;
			}

			FStringOutputDevice Errors;
			const TCHAR* Buffer = *Trimmed;
			FUAFAnimNodeDescEx::StaticStruct()->ImportText(Buffer, &OutDescEx, nullptr, PPF_None, &Errors, FUAFAnimNodeDescEx::StaticStruct()->GetName());

			return Errors.IsEmpty() && OutDescEx.Get().IsValid();
		}

		/** Parses PastedText as a bare descriptor, the form FInstancedStruct exports: /Script/Module.Struct(...). */
		static TInstancedStruct<FUAFAnimNodeDesc> TryParseDesc(const FString& PastedText)
		{
			TInstancedStruct<FUAFAnimNodeDesc> Result;

			const FString Trimmed = PastedText.TrimStartAndEnd();
			if (!Trimmed.StartsWith(TEXT("/Script/")))
			{
				return Result;
			}

			FStringOutputDevice Errors;
			FInstancedStruct Parsed;
			const TCHAR* Buffer = *Trimmed;
			FInstancedStruct::StaticStruct()->ImportText(Buffer, &Parsed, nullptr, PPF_None, &Errors, FInstancedStruct::StaticStruct()->GetName());

			const UScriptStruct* ParsedStruct = Parsed.GetScriptStruct();
			if (!Errors.IsEmpty() || ParsedStruct == nullptr || !ParsedStruct->IsChildOf(FUAFAnimNodeDesc::StaticStruct()))
			{
				return Result;
			}

			Result.InitializeAsScriptStruct(ParsedStruct, Parsed.GetMemory());
			return Result;
		}

		/**
		 * Resolves PastedText as asset references. Copying an object property or a content browser entry gives
		 * Class'/Game/Path.Asset', one per line, which ExportTextPathToObjectPath reduces to a plain object path.
		 *
		 * Assets the graph's owning asset may not legally reference are skipped, so pasting an asset reaches exactly
		 * what dropping one does - see GatherDroppableAssets in the schema, which applies the same filter.
		 */
		static void ResolvePastedAssets(const UEdGraph& Graph, const FString& PastedText, TArray<UObject*>& OutAssets)
		{
			TArray<FString> Lines;
			PastedText.ParseIntoArrayLines(Lines);

			const TSharedPtr<IAssetReferenceFilter> ReferenceFilter = MakeGraphReferenceFilter(&Graph);

			for (const FString& Line : Lines)
			{
				const FString Trimmed = Line.TrimStartAndEnd();
				if (Trimmed.IsEmpty())
				{
					continue;
				}

				const FString ObjectPath = FPackageName::ExportTextPathToObjectPath(Trimmed);
				if (!FPackageName::IsValidObjectPath(ObjectPath))
				{
					continue;
				}

				// Only load once the path looks plausible: pasting arbitrary text should not hit the asset registry.
				if (UObject* Asset = FSoftObjectPath(ObjectPath).TryLoad())
				{
					if (CanReferenceAsset(ReferenceFilter, FAssetData(Asset))
						&& FUAFAnimNodeDescFactoryBridge::CanMakeNodeFromAsset(Asset))
					{
						OutAssets.Add(Asset);
					}
				}
			}
		}
	}

	bool SetNodeAsset(UUAFAnimTreeEdGraphNode& Node, UObject* Asset)
	{
		const TInstancedStruct<UE::UAF::FUAFAnimNodeDesc> Desc = FUAFAnimNodeDescFactoryBridge::MakeDesc(Asset, Node.NodeData);
		if (!Desc.IsValid())
		{
			// The node selector offers only assets that the factory allows, so a registered asset refused here has
			// registry data that is out of date, which the author needs to hear about. An unregistered asset makes no
			// node at all, so the refusal message does not apply to it
			if (Asset != nullptr && FUAFAnimNodeDataFactory::IsAssetRegistered(Asset->GetClass()))
			{
				// A graph node allows modifiers, see CreateUAFAnimNodeDescFromObjectWithSettings
				FUAFAnimNodeDataFactory::SpawnAssetRefusedNotification(Asset, FUAFAnimNodeDataFactory::FAssetFilterContext());
			}
			return false;
		}

		const bool bDescTypeChanged = Desc.GetScriptStruct() != Node.NodeData.GetScriptStruct();

		const FScopedTransaction Transaction(LOCTEXT("SetNodeAssetTransaction", "Set Node Asset"));
		Node.Modify();
		Node.NodeData = Desc;
		Node.SanitizeChildNodeEntries();

		// Only when the type changed, since a different type can declare different child node entries. Rebuilding pins
		// leaves the open panel holding widgets for pins that no longer exist, so it has to be told to rebuild too.
		if (bDescTypeChanged)
		{
			Node.ReconstructNode();

			if (UEdGraph* Graph = Node.GetGraph())
			{
				Graph->NotifyGraphChanged();
			}
		}

		Node.MarkGraphModifiedForCompile();

		return true;
	}

	FString ExportNodesToText(const TSet<UObject*>& Selection)
	{
		// The output node is not copyable, and neither is anything from another kind of graph, so filter first: passing
		// the raw selection would export the output node and then paste a second one in. Comments go along.
		TSet<UObject*> Copyable;
		Copyable.Reserve(Selection.Num());

		for (UObject* SelectedObject : Selection)
		{
			const UEdGraphNode* Node = Cast<UEdGraphNode>(SelectedObject);
			if (Node != nullptr && (Node->IsA<UUAFAnimTreeEdGraphNode>() || Node->IsA<UEdGraphNode_Comment>()) && Node->CanDuplicateNode())
			{
				Copyable.Add(SelectedObject);
			}
		}

		if (Copyable.IsEmpty())
		{
			return FString();
		}

		FString ExportedText;
		FEdGraphUtilities::ExportNodesToText(Copyable, ExportedText);
		return ExportedText;
	}

	bool CanPasteText(const UUAFAnimTreeEdGraph& Graph, const FString& PastedText)
	{
		if (PastedText.IsEmpty())
		{
			return false;
		}

		if (FEdGraphUtilities::CanImportNodesFromText(&Graph, PastedText))
		{
			return true;
		}

		FUAFAnimNodeDescEx DescEx;
		if (Private::TryParseDescEx(PastedText, DescEx))
		{
			return true;
		}

		if (Private::TryParseDesc(PastedText).IsValid())
		{
			return true;
		}

		TArray<UObject*> Assets;
		Private::ResolvePastedAssets(Graph, PastedText, Assets);
		return !Assets.IsEmpty();
	}

	FGraphBuildResult PasteText(UUAFAnimTreeEdGraph& Graph, const FVector2f& Location, const FString& PastedText)
	{
		FGraphBuildResult Result;

		if (FEdGraphUtilities::CanImportNodesFromText(&Graph, PastedText))
		{
			TSet<UEdGraphNode*> PastedNodes;
			FEdGraphUtilities::ImportNodesFromText(&Graph, PastedText, PastedNodes);

			FVector2f Center = FVector2f::ZeroVector;
			for (UEdGraphNode* PastedNode : PastedNodes)
			{
				Center += FVector2f(static_cast<float>(PastedNode->NodePosX), static_cast<float>(PastedNode->NodePosY));
			}
			if (!PastedNodes.IsEmpty())
			{
				Center /= static_cast<float>(PastedNodes.Num());
			}

			for (UEdGraphNode* PastedNode : PastedNodes)
			{
				// A fresh guid per node, or the copies collide with their originals.
				PastedNode->CreateNewGuid();
				PastedNode->NodePosX = FMath::RoundToInt(PastedNode->NodePosX - Center.X + Location.X);
				PastedNode->NodePosY = FMath::RoundToInt(PastedNode->NodePosY - Center.Y + Location.Y);
				PastedNode->SnapToGrid(SNodePanel::GetSnapGridSize());

				if (UUAFAnimTreeEdGraphNode* AnimNode = Cast<UUAFAnimTreeEdGraphNode>(PastedNode))
				{
					Result.CreatedNodes.Add(AnimNode);
					Result.RootNode = AnimNode;
				}
			}

			FEdGraphUtilities::PostProcessPastedNodes(PastedNodes);

			// Pasted comments are selected along with the anim nodes, so the paste can be dragged into place as a whole.
			// bFromUI for the reason SelectNodes gives
			if (!PastedNodes.IsEmpty())
			{
				TSet<const UEdGraphNode*> Selection;
				Selection.Reserve(PastedNodes.Num());
				for (const UEdGraphNode* PastedNode : PastedNodes)
				{
					Selection.Add(PastedNode);
				}
				Graph.SelectNodeSet(Selection, /*bFromUI*/ true);
			}

			return Result;
		}

		// The descriptor paths build from scratch with no positions of their own, so they need laying out where the
		// user asked; the node path already carries relative positions and has been recentered above.
		bool bNeedsLayout = false;

		FUAFAnimNodeDescEx DescEx;
		if (Private::TryParseDescEx(PastedText, DescEx))
		{
			Result = BuildNodesFromDescEx(Graph, DescEx);
			bNeedsLayout = true;
		}
		else if (const TInstancedStruct<UE::UAF::FUAFAnimNodeDesc> Desc = Private::TryParseDesc(PastedText); Desc.IsValid())
		{
			Result = BuildNodesFromDesc(Graph, Desc);
			bNeedsLayout = true;
		}
		else
		{
			TArray<UObject*> Assets;
			Private::ResolvePastedAssets(Graph, PastedText, Assets);

			FVector2f AssetLocation = Location;
			for (UObject* Asset : Assets)
			{
				if (UUAFAnimTreeEdGraphNode* Node = CreateNodeForAsset(Graph, Asset, AssetLocation))
				{
					Result.CreatedNodes.Add(Node);
					Result.RootNode = Node;
					AssetLocation.Y += Private::EstimatedNodeHeight + Private::RowGap;
				}
			}
		}

		if (bNeedsLayout && Result.RootNode != nullptr)
		{
			LayoutSubtree(*Result.RootNode, Location);
		}

		SelectNodes(Graph, Result.CreatedNodes);

		return Result;
	}

	void RefreshNodeCompilerMessageWidgets(const UUAFAnimTreeEdGraph& Graph)
	{
		for (const UEdGraphNode* Node : Graph.Nodes)
		{
			if (Node == nullptr)
			{
				continue;
			}

			// DEPRECATED_NodeWidget is the only route to refresh the messages panel on a node
			// FBlueprintEditor::OnBlueprintChanged does exactly this after a compile for the same reason
			if (const TSharedPtr<SGraphNode> NodeWidget = Node->DEPRECATED_NodeWidget.Pin())
			{
				NodeWidget->RefreshErrorInfo();
			}
		}
	}

	void LayoutGraph(UUAFAnimTreeEdGraph& Graph)
	{
		if (UUAFAnimTreeEdGraphOutputNode* OutputNode = Graph.FindOutputNode())
		{
			LayoutSubtreeInPlace(*OutputNode);
		}
	}

	void LayoutSubtree(UUAFAnimTreeEdGraphNode& Root, const FVector2f& RootTopLeft)
	{
		Root.Modify();
		Root.NodePosX = FMath::RoundToInt(RootTopLeft.X);
		Root.NodePosY = FMath::RoundToInt(RootTopLeft.Y);

		// The subtree was just built, wherever its nodes happened to be created, so what a comment looks to contain
		// says nothing about where they belong. And the user just put it there, so the nodes already there stay too.
		Private::RunLayout(Root, Private::FLayoutFollowUp());
	}

	void LayoutSubtreeInPlace(UEdGraphNode& Root)
	{
		Private::FLayoutFollowUp FollowUp;
		FollowUp.bMoveCoveredNodes = true;
		if (const UEdGraph* Graph = Root.GetGraph())
		{
			FollowUp.CommentFits = Private::GatherCommentFits(*Graph);
		}

		Private::RunLayout(Root, MoveTemp(FollowUp));
	}

	void RecordSelection(const UEdGraph& Graph, const TSet<UObject*>& Selection)
	{
		// Drop graphs that have gone, so the map does not grow over a long session
		for (auto It = Private::RecordedSelections.CreateIterator(); It; ++It)
		{
			if (!It.Key().IsValid())
			{
				It.RemoveCurrent();
			}
		}

		TArray<TWeakObjectPtr<UEdGraphNode>>& Recorded = Private::RecordedSelections.FindOrAdd(&Graph);
		Recorded.Reset();
		for (UObject* SelectedObject : Selection)
		{
			if (UEdGraphNode* Node = Cast<UEdGraphNode>(SelectedObject))
			{
				Recorded.Add(Node);
			}
		}
	}

	void ClearRecordedSelection(const UEdGraph& Graph)
	{
		Private::RecordedSelections.Remove(&Graph);
	}

	bool GetSelectionBounds(const UEdGraph& Graph, FSlateRect& OutBounds)
	{
		const TArray<TWeakObjectPtr<UEdGraphNode>>* Recorded = Private::RecordedSelections.Find(&Graph);
		if (Recorded == nullptr)
		{
			return false;
		}

		// A node deleted since it was selected leaves the graph without being destroyed, so it is still a live object
		TArray<TWeakObjectPtr<UEdGraphNode>> InGraph;
		for (const TWeakObjectPtr<UEdGraphNode>& WeakNode : *Recorded)
		{
			if (const UEdGraphNode* Node = WeakNode.Get(); Node != nullptr && Graph.Nodes.Contains(Node))
			{
				InGraph.Add(WeakNode);
			}
		}

		FSlateRect ContentBounds;
		if (!Private::GetContentBounds(InGraph, ContentBounds))
		{
			return false;
		}

		OutBounds = ContentBounds.ExtendBy(FMargin(Private::CommentPadding));
		return true;
	}
}

#undef LOCTEXT_NAMESPACE
