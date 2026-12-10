// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "Editor.h"
#include "Editor/Transactor.h"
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

	// Resets the editor transaction buffer if any undo entry records an object in InPackage. A later undo over a test's
	// garbage package crashes. The buffer cannot drop single entries, so a reset also clears unrelated history.
	inline void ResetTransactionsRecordingPackage(const UPackage* InPackage)
	{
		if (!InPackage || !GEditor || !GEditor->Trans)
		{
			return;
		}

		TArray<UObject*> TransactionObjects;
		for (int32 Index = 0; Index < GEditor->Trans->GetQueueLength(); ++Index)
		{
			const FTransaction* Transaction = GEditor->Trans->GetTransaction(Index);
			if (!Transaction)
			{
				continue;
			}

			TransactionObjects.Reset();
			Transaction->GetTransactionObjects(TransactionObjects);
			const bool bRecordsPackage = TransactionObjects.ContainsByPredicate([InPackage](const UObject* InObject)
			{
				return InObject && (InObject->GetPackage() == InPackage);
			});
			if (bRecordsPackage)
			{
				GEditor->ResetTransaction(INVTEXT("MetaSound editor test teardown"));
				return;
			}
		}
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
