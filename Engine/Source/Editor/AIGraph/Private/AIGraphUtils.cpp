// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// ExportNodesToText and PasteNodesFromText are a deliberate copy of the FAIGraphEditor copy and paste logic
// (FAIGraphEditor::CopySelectedNodes and FAIGraphEditor::PasteNodesHere in AIGraphEditor.cpp), kept so the shared editor
// stays untouched. Extracting a shared helper in AIGraph that both call would unify them.

#include "AIGraphUtils.h"

#include "AIGraph.h"
#include "AIGraphNode.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphNode_Comment.h"
#include "EdGraphUtilities.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Layout/SlateRect.h"
#include "Misc/Optional.h"
#include "Math/IntRect.h"
#include "ScopedTransaction.h"

namespace UE::AIGraph
{
	FString ExportNodesToText(TConstArrayView<UEdGraphNode*> Roots, bool bWithDescendants)
	{
		// roots export in the order given, so a paste lands them in the graph in that order; descendants follow in link order
		TSet<UObject*> Nodes;
		TArray<UEdGraphNode*> Pending(Roots);
		for (int32 Index = 0; Index < Pending.Num(); ++Index)
		{
			UEdGraphNode* Node = Pending[Index];
			if (!Node || Nodes.Contains(Node))
			{
				continue;
			}
			Nodes.Add(Node);
			if (!bWithDescendants)
			{
				continue;
			}
			for (const UEdGraphPin* Pin : Node->Pins)
			{
				if (!Pin || Pin->Direction != EGPD_Output)
				{
					continue;
				}
				for (const UEdGraphPin* Linked : Pin->LinkedTo)
				{
					if (Linked)
					{
						Pending.Add(Linked->GetOwningNode());
					}
				}
			}
		}

		// subnodes travel with their parent and find it again on paste through CopySubNodeIndex
		// as in the editor, a subnode picked alongside its parent is stamped twice, once as a root and once by its parent
		TArray<UAIGraphNode*> SubNodes;
		int32 CopySubNodeIndex = 0;
		for (UObject* Object : Nodes)
		{
			UEdGraphNode* Node = CastChecked<UEdGraphNode>(Object);
			Node->PrepareForCopying();
			if (UAIGraphNode* AINode = Cast<UAIGraphNode>(Node))
			{
				AINode->CopySubNodeIndex = CopySubNodeIndex;
				for (UAIGraphNode* SubNode : AINode->SubNodes)
				{
					SubNode->CopySubNodeIndex = CopySubNodeIndex;
					SubNodes.Add(SubNode);
				}
				CopySubNodeIndex++;
			}
		}
		for (UAIGraphNode* SubNode : SubNodes)
		{
			Nodes.Add(SubNode);
			SubNode->PrepareForCopying();
		}

		FString ExportedText;
		FEdGraphUtilities::ExportNodesToText(Nodes, ExportedText);

		for (UObject* Object : Nodes)
		{
			if (UAIGraphNode* AINode = Cast<UAIGraphNode>(Object))
			{
				AINode->PostCopyNode();
			}
		}
		return ExportedText;
	}

	TSet<UEdGraphNode*> PasteNodesFromText(TNotNull<UEdGraph*> Graph, const FString& Text, const FVector2D& Location, UAIGraphNode* SubnodeParent
		, FPasteFixup Fixup)
	{
		TSet<UEdGraphNode*> PastedNodes;
		UAIGraph* AIGraph = Cast<UAIGraph>(Graph);
		Graph->Modify();
		if (AIGraph)
		{
			AIGraph->LockUpdates();
		}

		FEdGraphUtilities::ImportNodesFromText(Graph, Text, /*out*/ PastedNodes);

		// average position of the top-level nodes, so they keep their relative layout around Location
		FVector2D AvgNodePosition(0.0f, 0.0f);
		int32 AvgCount = 0;
		for (UEdGraphNode* EdNode : PastedNodes)
		{
			const UAIGraphNode* AINode = Cast<UAIGraphNode>(EdNode);
			if (EdNode && (AINode == nullptr || !AINode->IsSubNode()))
			{
				AvgNodePosition.X += EdNode->NodePosX;
				AvgNodePosition.Y += EdNode->NodePosY;
				++AvgCount;
			}
		}
		if (AvgCount > 0)
		{
			// the editor's float reciprocal, so a pasted node snaps to the same grid step as the editor's paste
			const float InvNumNodes = 1.0f / static_cast<float>(AvgCount);
			AvgNodePosition.X *= InvNumNodes;
			AvgNodePosition.Y *= InvNumNodes;
		}

		bool bPastedParentNode = false;
		TMap<FGuid/*New*/, FGuid/*Old*/> NewToOldNodeMapping;
		TMap<int32, UAIGraphNode*> ParentMap;
		for (UEdGraphNode* PasteNode : PastedNodes)
		{
			UAIGraphNode* PasteAINode = Cast<UAIGraphNode>(PasteNode);
			if (PasteNode && (PasteAINode == nullptr || !PasteAINode->IsSubNode()))
			{
				bPastedParentNode = true;
				PasteNode->NodePosX = static_cast<int32>((PasteNode->NodePosX - AvgNodePosition.X) + Location.X);
				PasteNode->NodePosY = static_cast<int32>((PasteNode->NodePosY - AvgNodePosition.Y) + Location.Y);
				PasteNode->SnapToGrid(16);

				const FGuid OldGuid = PasteNode->NodeGuid;
				PasteNode->CreateNewGuid();
				NewToOldNodeMapping.Add(PasteNode->NodeGuid, OldGuid);

				if (PasteAINode)
				{
					PasteAINode->RemoveAllSubNodes();
					ParentMap.Add(PasteAINode->CopySubNodeIndex, PasteAINode);
				}
			}
		}

		for (UEdGraphNode* EdNode : PastedNodes)
		{
			UAIGraphNode* PasteNode = Cast<UAIGraphNode>(EdNode);
			if (PasteNode && PasteNode->IsSubNode())
			{
				const FGuid OldGuid = PasteNode->NodeGuid;
				PasteNode->NodePosX = 0;
				PasteNode->NodePosY = 0;

				// a subnode lives on its parent, not in the graph's node list
				PasteNode->DestroyNode();

				PasteNode->ParentNode = ParentMap.FindRef(PasteNode->CopySubNodeIndex);
				if (PasteNode->ParentNode)
				{
					PasteNode->ParentNode->AddSubNode(PasteNode, Graph);
				}
				else if (!bPastedParentNode && SubnodeParent)
				{
					PasteNode->ParentNode = SubnodeParent;
					SubnodeParent->AddSubNode(PasteNode, Graph);
				}
				NewToOldNodeMapping.Add(PasteNode->NodeGuid, OldGuid);
			}
		}

		Fixup(PastedNodes, NewToOldNodeMapping);

		if (AIGraph)
		{
			AIGraph->UpdateClassData();
			AIGraph->OnNodesPasted(Text);
			AIGraph->UnlockUpdates();
		}

		if (UObject* GraphOwner = Graph->GetOuter())
		{
			GraphOwner->PostEditChange();
			GraphOwner->MarkPackageDirty();
		}
		return PastedNodes;
	}
}

namespace UE::AIGraph
{
	namespace Private
	{
		// Comment boxes are plain UEdGraphNode_Comment nodes only on schemas that keep them in the node list; an AI graph does,
		// others may rebuild their comments from asset data and drop a node added here.
		UAIGraph* GetCommentBoxGraph(const UEdGraphNode_Comment* CommentBox, const TCHAR* Verb)
		{
			if (!CommentBox)
			{
				UKismetSystemLibrary::RaiseScriptError(TEXT("CommentBox is null."));
				return nullptr;
			}
			UAIGraph* Graph = Cast<UAIGraph>(CommentBox->GetGraph());
			if (!Graph || !Graph->Nodes.Contains(CommentBox))
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s is not a comment box of an AI graph; cannot %s it.")
					, *CommentBox->GetName(), Verb));
				return nullptr;
			}
			return Graph;
		}

		UEdGraphNode_Comment* SpawnCommentBox(TNotNull<UAIGraph*> Graph, const FString& Text, const FIntRect& Bounds)
		{
			const FScopedTransaction Transaction(NSLOCTEXT("AIGraph", "AddCommentBox", "Add Comment Box"));
			Graph->Modify();
			UEdGraphNode_Comment* Comment = NewObject<UEdGraphNode_Comment>(Graph, NAME_None, RF_Transactional);
			Comment->SetBounds(FSlateRect(Bounds.Min.X, Bounds.Min.Y, Bounds.Max.X, Bounds.Max.Y));
			Comment->CreateNewGuid();
			Graph->AddNode(Comment, /*bUserAction*/true, /*bSelectNewNode*/false);
			Comment->PostPlacedNewNode();
			Comment->AllocateDefaultPins();
			// PostPlacedNewNode writes the default label
			Comment->NodeComment = Text;
			Graph->MarkPackageDirty();
			return Comment;
		}
	}

	FIntRect MakeNodeRect(const FIntPoint& Position, int32 Width, int32 Height)
	{
		const int64 Right = FMath::Min<int64>(static_cast<int64>(Position.X) + FMath::Max(Width, 1), MAX_int32);
		const int64 Bottom = FMath::Min<int64>(static_cast<int64>(Position.Y) + FMath::Max(Height, 1), MAX_int32);
		return FIntRect(Position.X, Position.Y, static_cast<int32>(Right), static_cast<int32>(Bottom));
	}

	FIntRect GetNodeRect(const UEdGraphNode& Node)
	{
		const int32 Width = Node.NodeWidth > 0 ? Node.NodeWidth : UnmeasuredNodeWidth;
		const int32 Height = Node.NodeHeight > 0 ? Node.NodeHeight : UnmeasuredNodeHeight;
		return MakeNodeRect(FIntPoint(Node.NodePosX, Node.NodePosY), Width, Height);
	}

	namespace Private
	{
		// The padded union of the nodes' rectangles in int64, so no step can overflow before the range check.
		FInt64Rect PaddedBounds(TConstArrayView<UEdGraphNode*> Nodes, int32 Padding, FNodeRectFunction NodeRect)
		{
			FInt64Rect Padded;
			for (int32 Index = 0; Index < Nodes.Num(); ++Index)
			{
				const FIntRect Rect = NodeRect(*Nodes[Index]);
				const FInt64Rect Wide(Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y);
				if (Index == 0)
				{
					Padded = Wide;
				}
				else
				{
					Padded.Union(Wide);
				}
			}
			Padded.Min -= FInt64Point(Padding, Padding);
			Padded.Max += FInt64Point(Padding, Padding);
			return Padded;
		}

		bool IsWithinCoordinateRange(const FInt64Rect& Rect)
		{
			return Rect.Min.X >= -MaxCommentBoxCoordinate && Rect.Min.Y >= -MaxCommentBoxCoordinate
				&& Rect.Max.X <= MaxCommentBoxCoordinate && Rect.Max.Y <= MaxCommentBoxCoordinate;
		}
	}

	namespace Private
	{
		// CheckCommentBoxNodes: the padded bounds when the arguments pass, unset after a raise.
		TOptional<FInt64Rect> CheckCommentBoxNodes(const UAIGraph* Graph, TConstArrayView<UEdGraphNode*> Nodes, int32 Padding
			, FNodeRectFunction NodeRect);
	}

	bool CheckCommentBoxNodes(const UAIGraph* Graph, TConstArrayView<UEdGraphNode*> Nodes, int32 Padding, FNodeRectFunction NodeRect)
	{
		return Private::CheckCommentBoxNodes(Graph, Nodes, Padding, NodeRect).IsSet();
	}

	TOptional<FInt64Rect> Private::CheckCommentBoxNodes(const UAIGraph* Graph, TConstArrayView<UEdGraphNode*> Nodes, int32 Padding
		, FNodeRectFunction NodeRect)
	{
		if (!Graph)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Graph is null."));
			return {};
		}
		if (Nodes.IsEmpty())
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Nodes is empty; pass the nodes to enclose, or use AddCommentBoxAt for an empty box."));
			return {};
		}
		if (Padding < 0 || Padding > MaxCommentBoxPadding)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Padding is %d; it must be between 0 and %d.")
				, Padding, MaxCommentBoxPadding));
			return {};
		}
		for (int32 Index = 0; Index < Nodes.Num(); ++Index)
		{
			const UEdGraphNode* Node = Nodes[Index];
			if (!Node)
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Nodes[%d] is null."), Index));
				return {};
			}
			if (!Graph->Nodes.Contains(Node))
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s is not a node of %s."), *Node->GetName(), *Graph->GetName()));
				return {};
			}
		}
		const FInt64Rect Padded = PaddedBounds(Nodes, Padding, NodeRect);
		if (!IsWithinCoordinateRange(Padded))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("The box around these nodes would exceed the graph's coordinate range of %d.")
				, MaxCommentBoxCoordinate));
			return {};
		}
		return Padded;
	}

	bool CheckCommentBoxRect(const FIntRect& Rect)
	{
		// range first, in int64: Width() and Abs() on int32 extremes overflow
		if (!Private::IsWithinCoordinateRange(FInt64Rect(Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y)))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Rect %s exceeds the graph's coordinate range of %d.")
				, *Rect.ToString(), MaxCommentBoxCoordinate));
			return false;
		}
		if (Rect.Width() <= 0 || Rect.Height() <= 0)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Rect %s has no area."), *Rect.ToString()));
			return false;
		}
		return true;
	}

	UEdGraphNode_Comment* AddCommentBoxAroundNodes(UAIGraph* Graph, const FString& Text, TConstArrayView<UEdGraphNode*> Nodes
		, int32 Padding, FNodeRectFunction NodeRect)
	{
		const TOptional<FInt64Rect> Checked = Private::CheckCommentBoxNodes(Graph, Nodes, Padding, NodeRect);
		if (!Checked.IsSet())
		{
			return nullptr;
		}
		const FInt64Rect& Padded = Checked.GetValue();
		const FIntRect Bounds(static_cast<int32>(Padded.Min.X), static_cast<int32>(Padded.Min.Y)
			, static_cast<int32>(Padded.Max.X), static_cast<int32>(Padded.Max.Y));
		UEdGraphNode_Comment* Comment = Private::SpawnCommentBox(Graph, Text, Bounds);
		for (UEdGraphNode* Node : Nodes)
		{
			if (!Comment->GetNodesUnderComment().Contains(Node))
			{
				Comment->AddNodeUnderComment(Node);
			}
		}
		return Comment;
	}

	UEdGraphNode_Comment* AddCommentBoxAt(UAIGraph* Graph, const FString& Text, const FIntRect& Rect)
	{
		if (!Graph)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Graph is null."));
			return nullptr;
		}
		if (!CheckCommentBoxRect(Rect))
		{
			return nullptr;
		}
		return Private::SpawnCommentBox(Graph, Text, Rect);
	}

	TArray<UEdGraphNode_Comment*> GetCommentBoxes(const UAIGraph* Graph)
	{
		TArray<UEdGraphNode_Comment*> Boxes;
		if (!Graph)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Graph is null."));
			return Boxes;
		}
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (UEdGraphNode_Comment* Comment = Cast<UEdGraphNode_Comment>(Node))
			{
				Boxes.Add(Comment);
			}
		}
		return Boxes;
	}

	TArray<UEdGraphNode*> GetNodesInCommentBox(const UEdGraphNode_Comment* CommentBox, FNodeRectFunction NodeRect)
	{
		TArray<UEdGraphNode*> Members;
		const UAIGraph* Graph = Private::GetCommentBoxGraph(CommentBox, TEXT("read"));
		if (!Graph)
		{
			return Members;
		}
		for (UObject* Object : CommentBox->GetNodesUnderComment())
		{
			UEdGraphNode* Node = Cast<UEdGraphNode>(Object);
			if (Node && !Node->IsA<UEdGraphNode_Comment>() && Graph->Nodes.Contains(Node))
			{
				Members.Add(Node);
			}
		}
		if (!Members.IsEmpty())
		{
			return Members;
		}
		// a box placed from a rectangle, or whose registered nodes are all gone: whatever lies inside it now
		const FIntRect Box = GetNodeRect(*CommentBox);
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (Node && !Node->IsA<UEdGraphNode_Comment>() && Box.Contains(NodeRect(*Node)))
			{
				Members.Add(Node);
			}
		}
		return Members;
	}

	void RemoveCommentBox(UEdGraphNode_Comment* CommentBox)
	{
		UAIGraph* Graph = Private::GetCommentBoxGraph(CommentBox, TEXT("remove"));
		if (!Graph)
		{
			return;
		}
		const FScopedTransaction Transaction(NSLOCTEXT("AIGraph", "RemoveCommentBox", "Remove Comment Box"));
		CommentBox->Modify();
		Graph->RemoveNode(CommentBox);
	}
}
