// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneStateMachineGraph.h"
#include "Nodes/SceneStateMachineEntryNode.h"
#include "SceneStateBindingUtils.h"

USceneStateMachineGraph::FOnParametersChanged USceneStateMachineGraph::OnParametersChangedDelegate;

USceneStateMachineGraph::USceneStateMachineGraph()
{
	bAllowRenaming = true;
	bAllowDeletion = true;
}

USceneStateMachineGraph::FOnParametersChanged::RegistrationType& USceneStateMachineGraph::OnParametersChanged()
{
	return OnParametersChangedDelegate;
}

void USceneStateMachineGraph::NotifyParametersChanged()
{
	OnParametersChangedDelegate.Broadcast(*this);
}

USceneStateMachineEntryNode* USceneStateMachineGraph::GetEntryNode() const
{
	USceneStateMachineEntryNode* LastEntryNode = nullptr;

	for (UEdGraphNode* Node : Nodes)
	{
		USceneStateMachineEntryNode* EntryNode = Cast<USceneStateMachineEntryNode>(Node);
		if (!EntryNode)
		{
			continue;
		}

		LastEntryNode = EntryNode;

		// Break immediately if the node connects to a state node
		if (LastEntryNode->GetStateNode())
		{
			break;
		}
	}

	return LastEntryNode;
}

void USceneStateMachineGraph::PostInitProperties()
{
	Super::PostInitProperties();

	if (!IsTemplate())
	{
		ParametersId = FGuid::NewGuid();
	}
}

void USceneStateMachineGraph::PostLoad()
{
	Super::PostLoad();

	for (TArray<TObjectPtr<UEdGraphNode>>::TIterator NodeIter(Nodes); NodeIter; ++NodeIter)
	{
		UEdGraphNode* Node = *NodeIter;
		if (!Node || Node->GetOuter() != this)
		{
			NodeIter.RemoveCurrent();
		}
	}
}

void USceneStateMachineGraph::PostDuplicate(bool bInDuplicateForPIE)
{
	Super::PostDuplicate(bInDuplicateForPIE);
	GenerateNewParametersId();
}

void USceneStateMachineGraph::PostEditImport()
{
	Super::PostEditImport();
	GenerateNewParametersId();
}

void USceneStateMachineGraph::GenerateNewParametersId()
{
	const FGuid OldParametersId = ParametersId;
	ParametersId = FGuid::NewGuid();

	UE::SceneState::HandleStructIdChanged(*this, OldParametersId, ParametersId);
}
