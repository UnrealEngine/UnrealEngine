// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "Metasound.h"
#include "MetasoundAssetBase.h"
#include "MetasoundEditorGraphNode.h"

// Reusable helpers for MetaSound editor-graph automation tests.
namespace Metasound::Test::EditorUtils
{
	// Returns the single pin of the given direction on a MetaSound editor node, or nullptr if there
	// is not exactly one such pin.
	inline UEdGraphPin* FindSinglePin(UMetasoundEditorGraphNode* InNode, EEdGraphPinDirection InDirection)
	{
		if (!InNode)
		{
			return nullptr;
		}

		UEdGraphPin* Found = nullptr;
		for (UEdGraphPin* Pin : InNode->Pins)
		{
			if (Pin && Pin->Direction == InDirection)
			{
				if (Found)
				{
					return nullptr;
				}
				Found = Pin;
			}
		}
		return Found;
	}

	// Returns the editor graph node for the given document NodeID within a patch, or nullptr.
	inline UMetasoundEditorGraphNode* FindEditorGraphNode(UMetaSoundPatch* InPatch, const FGuid& InNodeID)
	{
		if (!InPatch)
		{
			return nullptr;
		}

		FMetasoundAssetBase* AssetBase = static_cast<FMetasoundAssetBase*>(InPatch);
		UEdGraph* Graph = AssetBase->GetGraph();
		if (!Graph)
		{
			return nullptr;
		}

		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (UMetasoundEditorGraphNode* MSNode = Cast<UMetasoundEditorGraphNode>(Node))
			{
				if (MSNode->GetNodeID() == InNodeID)
				{
					return MSNode;
				}
			}
		}
		return nullptr;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
