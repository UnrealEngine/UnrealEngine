// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Scripting/ConversationNodeClipboard.h"

#include "AIGraph.h"
#include "AIGraphNode.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraphUtilities.h"

namespace UE::ConversationGraph::Clipboard
{
	// FAIGraphEditor::CopySelectedNodes over Nodes instead of the editor's selection, without the clipboard
	FString ExportNodesToText(TConstArrayView<UEdGraphNode*> Nodes)
	{
		TSet<UObject*> ExportedNodes;
		TArray<UAIGraphNode*> SubNodes;

		FString ExportedText;

		int32 CopySubNodeIndex = 0;
		for (UEdGraphNode* Node : Nodes)
		{
			UAIGraphNode* AINode = Cast<UAIGraphNode>(Node);
			if (Node == nullptr)
			{
				continue;
			}
			ExportedNodes.Add(Node);

			Node->PrepareForCopying();

			if (AINode)
			{
				AINode->CopySubNodeIndex = CopySubNodeIndex;

				// append all subnodes for selection
				for (int32 Idx = 0; Idx < AINode->SubNodes.Num(); Idx++)
				{
					AINode->SubNodes[Idx]->CopySubNodeIndex = CopySubNodeIndex;
					SubNodes.Add(AINode->SubNodes[Idx]);
				}

				CopySubNodeIndex++;
			}
		}

		for (int32 Idx = 0; Idx < SubNodes.Num(); Idx++)
		{
			ExportedNodes.Add(SubNodes[Idx]);
			SubNodes[Idx]->PrepareForCopying();
		}

		FEdGraphUtilities::ExportNodesToText(ExportedNodes, ExportedText);

		for (UObject* Exported : ExportedNodes)
		{
			UAIGraphNode* Node = Cast<UAIGraphNode>(Exported);
			if (Node)
			{
				Node->PostCopyNode();
			}
		}
		return ExportedText;
	}

	// FAIGraphEditor::PasteNodesHere without the transaction, the clipboard, the selection, the selected subnode parent,
	// the virtual FixupPastedNodes call (FConversationEditor's override forwards to the empty base), NotifyGraphChanged and the
	// graph owner's PostEditChange and MarkPackageDirty
	FPastedNodes PasteNodesFromText(UEdGraph& Graph, const FString& Text, const FVector2D& Location)
	{
		FPastedNodes Result;
		UEdGraph* EdGraph = &Graph;
		UAIGraph* AIGraph = Cast<UAIGraph>(EdGraph);

		EdGraph->Modify();
		if (AIGraph)
		{
			AIGraph->LockUpdates();
		}

		// Import the nodes
		TSet<UEdGraphNode*>& PastedNodes = Result.Nodes;
		FEdGraphUtilities::ImportNodesFromText(EdGraph, Text, /*out*/ PastedNodes);

		//Average position of nodes so we can move them while still maintaining relative distances to each other
		FVector2D AvgNodePosition(0.0f, 0.0f);

		// Number of nodes used to calculate AvgNodePosition
		int32 AvgCount = 0;

		for (TSet<UEdGraphNode*>::TIterator It(PastedNodes); It; ++It)
		{
			UEdGraphNode* EdNode = *It;
			UAIGraphNode* AINode = Cast<UAIGraphNode>(EdNode);
			if (EdNode && (AINode == nullptr || !AINode->IsSubNode()))
			{
				AvgNodePosition.X += EdNode->NodePosX;
				AvgNodePosition.Y += EdNode->NodePosY;
				++AvgCount;
			}
		}

		if (AvgCount > 0)
		{
			float InvNumNodes = 1.0f / float(AvgCount);
			AvgNodePosition.X *= InvNumNodes;
			AvgNodePosition.Y *= InvNumNodes;
		}

		TMap<FGuid/*New*/, FGuid/*Old*/>& NewToOldNodeMapping = Result.NewToOldGuid;

		TMap<int32, UAIGraphNode*> ParentMap;
		for (TSet<UEdGraphNode*>::TIterator It(PastedNodes); It; ++It)
		{
			UEdGraphNode* PasteNode = *It;
			UAIGraphNode* PasteAINode = Cast<UAIGraphNode>(PasteNode);

			if (PasteNode && (PasteAINode == nullptr || !PasteAINode->IsSubNode()))
			{
				const FVector::FReal NodePosX = (PasteNode->NodePosX - AvgNodePosition.X) + Location.X;
				const FVector::FReal NodePosY = (PasteNode->NodePosY - AvgNodePosition.Y) + Location.Y;

				PasteNode->NodePosX = static_cast<int32>(NodePosX);
				PasteNode->NodePosY = static_cast<int32>(NodePosY);

				PasteNode->SnapToGrid(16);

				const FGuid OldGuid = PasteNode->NodeGuid;

				// Give new node a different Guid from the old one
				PasteNode->CreateNewGuid();

				const FGuid NewGuid = PasteNode->NodeGuid;

				NewToOldNodeMapping.Add(NewGuid, OldGuid);

				if (PasteAINode)
				{
					PasteAINode->RemoveAllSubNodes();
					ParentMap.Add(PasteAINode->CopySubNodeIndex, PasteAINode);
				}
			}
		}

		for (TSet<UEdGraphNode*>::TIterator It(PastedNodes); It; ++It)
		{
			UAIGraphNode* PasteNode = Cast<UAIGraphNode>(*It);
			if (PasteNode && PasteNode->IsSubNode())
			{
				const FGuid OldGuid = PasteNode->NodeGuid;

				PasteNode->NodePosX = 0;
				PasteNode->NodePosY = 0;

				// remove subnode from graph, it will be referenced from parent node
				PasteNode->DestroyNode();

				PasteNode->ParentNode = ParentMap.FindRef(PasteNode->CopySubNodeIndex);
				if (PasteNode->ParentNode)
				{
					PasteNode->ParentNode->AddSubNode(PasteNode, EdGraph);
				}

				// Adding the sub-node will assign it a new GUID
				const FGuid NewGuid = PasteNode->NodeGuid;
				NewToOldNodeMapping.Add(NewGuid, OldGuid);
			}
		}

		if (AIGraph)
		{
			AIGraph->UpdateClassData();
			AIGraph->OnNodesPasted(Text);
			AIGraph->UnlockUpdates();
		}
		return Result;
	}
}
