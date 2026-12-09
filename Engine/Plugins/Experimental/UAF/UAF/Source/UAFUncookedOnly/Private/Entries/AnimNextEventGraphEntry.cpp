// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Entries/AnimNextEventGraphEntry.h"

#include "AnimNextRigVMAsset.h"
#include "UncookedOnlyUtils.h"
#include "AnimNextEdGraph.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "Module/RigUnit_AnimNextModuleEvents.h"
#include "RigVMFunctions/Execution/RigVMFunction_UserDefinedEvent.h"
#include "RigVMModel/RigVMController.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNextEventGraphEntry)

FText UAnimNextEventGraphEntry::GetDisplayName() const
{
	return FText::FromName(GraphName);
}

FText UAnimNextEventGraphEntry::GetDisplayNameTooltip() const
{
	return FText::FromName(GraphName);
}

void UAnimNextEventGraphEntry::SetEntryName(FName InName, bool bSetupUndoRedo)
{
	if(bSetupUndoRedo)
	{
		Modify();
	}

	const FString OldNameString = GraphName.ToString();
	GraphName = InName;

	// Ensure that rename is also applied to any event nodes referencing this graph
	if(Graph != nullptr)
	{
		URigVMController* Controller = GetImplementingOuter<IRigVMClientHost>()->GetController(Graph);
		for(URigVMNode* Node : Graph->GetNodes())
		{
			const URigVMUnitNode* UnitNode = Cast<URigVMUnitNode>(Node);
			if(UnitNode == nullptr || UnitNode->GetScriptStruct() == nullptr)
			{
				continue;
			}

			URigVMPin* EventNamePin = nullptr;
			if(UnitNode->GetScriptStruct()->IsChildOf(FRigUnit_AnimNextUserEvent::StaticStruct()))
			{
				EventNamePin = UnitNode->FindPin(GET_MEMBER_NAME_STRING_CHECKED(FRigUnit_AnimNextUserEvent, Name));
			}
			else if(UnitNode->GetScriptStruct()->IsChildOf(FRigVMFunction_UserDefinedEvent::StaticStruct()))
			{
				EventNamePin = UnitNode->FindPin(GET_MEMBER_NAME_STRING_CHECKED(FRigVMFunction_UserDefinedEvent, EventName));
			}

			if(EventNamePin != nullptr && EventNamePin->GetDefaultValue() == OldNameString)
			{
				Controller->SetPinDefaultValue(EventNamePin->GetPinPath(), InName.ToString(), true, bSetupUndoRedo, false, false);
			}
		}
	}

	BroadcastModified(EAnimNextEditorDataNotifType::EntryRenamed);
}

const FName& UAnimNextEventGraphEntry::GetGraphName() const
{
	return GraphName;
}

URigVMGraph* UAnimNextEventGraphEntry::GetRigVMGraph() const
{
	return Graph;
}

URigVMEdGraph* UAnimNextEventGraphEntry::GetEdGraph() const
{
	return EdGraph;
}

void UAnimNextEventGraphEntry::SetRigVMGraph(URigVMGraph* InGraph)
{
	Graph = InGraph;
}

void UAnimNextEventGraphEntry::SetEdGraph(URigVMEdGraph* InGraph)
{
	EdGraph = CastChecked<UAnimNextEdGraph>(InGraph, ECastCheckedType::NullAllowed);
}
