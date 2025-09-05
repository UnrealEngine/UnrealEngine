// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneStateTemplateData.h"
#include "Misc/EnumerateRange.h"
#include "SceneStateBindingUtils.h"
#include "SceneStateExecutionContext.h"
#include "SceneStateExecutionContextRegistry.h"
#include "SceneStateLog.h"
#include "StructUtils/UserDefinedStruct.h"
#include "Tasks/SceneStateTask.h"
#include "Tasks/SceneStateTaskBindingExtension.h"
#include "Tasks/SceneStateTaskInstance.h"

FSceneStateTemplateData::FSceneStateTemplateData(TNotNull<const UClass*> InOwnerClass)
	: OwnerClass(InOwnerClass)
{
}

const FSceneState* FSceneStateTemplateData::GetRootState() const
{
	if (States.IsValidIndex(RootStateIndex))
	{
		return &States[RootStateIndex];	
	}
	return nullptr;
}

const FSceneStateMachine* FSceneStateTemplateData::FindStateMachine(const FGuid& InStateMachineId) const
{
	const uint16* StateMachineIndex = StateMachineIdToIndex.Find(InStateMachineId);
	if (StateMachineIndex && StateMachines.IsValidIndex(*StateMachineIndex))
	{
		return &StateMachines[*StateMachineIndex];
	}
	return nullptr;
}

const UStruct* FSceneStateTemplateData::FindDataStruct(const FSceneStateBindingDataHandle& InDataHandle)
{
	const uint16 DataIndex = InDataHandle.GetDataIndex();
	const uint16 DataSubIndex = InDataHandle.GetDataSubIndex();

	if (InDataHandle.IsExternalDataType())
	{
		// Todo: unsupported external sources
		return nullptr;
	}

	const ESceneStateDataType DataType = static_cast<ESceneStateDataType>(InDataHandle.GetDataType());

	switch (DataType)
	{
	case ESceneStateDataType::Root:
		return OwnerClass;

	case ESceneStateDataType::Task:
		return TaskInstances[DataIndex].GetScriptStruct();

	case ESceneStateDataType::EventHandler:
		return EventHandlers[DataIndex].GetEventSchemaHandle().GetEventStruct();

	case ESceneStateDataType::TaskExtension:
		if (const FSceneStateTask* Task = Tasks[DataIndex].GetPtr<const FSceneStateTask>())
		{
			if (const FSceneStateTaskBindingExtension* BindingExtension = Task->GetBindingExtension())
			{
				FStructView DataView;
				if (BindingExtension->FindDataByIndex(TaskInstances[DataIndex], DataSubIndex, DataView))
				{
					return DataView.GetScriptStruct();
				}
			}
		}
		break;

	case ESceneStateDataType::Transition:
		return TransitionParameters[DataIndex].GetPropertyBagStruct();

	case ESceneStateDataType::StateMachine:
		return StateMachines[DataIndex].GetParametersStruct();

	case ESceneStateDataType::Function:
		return FunctionInstances[DataIndex].GetScriptStruct();
	}

	return nullptr;
}

void FSceneStateTemplateData::ResolveBindings()
{
	UE::SceneState::PatchBindingCollection(
		{
			.BindingCollection = BindingCollection,
			.FindDataStructFunctor = [this](const FSceneStateBindingDataHandle& InDataHandle)->const UStruct*
			{
				return FindDataStruct(InDataHandle);
			}
		});

	// Resolves property paths used by bindings a store property pointers
	if (!BindingCollection.ResolvePaths())
	{
		UE_LOG(LogSceneState, Warning, TEXT("Failed to resolve bindings. Try compiling the template data again."));
	}
}

void FSceneStateTemplateData::Link()
{
	for (TEnumerateRef<FSceneStateTransition> Transition : EnumerateRange(Transitions))
	{
		if (TransitionLinks.IsValidIndex(Transition.GetIndex()))
		{
			Transition->Link(TransitionLinks[Transition.GetIndex()], OwnerClass);
		}
	}

	for (TEnumerateRef<FSceneStateConduit> Conduit : EnumerateRange(Conduits))
	{
		if (ConduitLinks.IsValidIndex(Conduit.GetIndex()))
		{
			Conduit->Link(ConduitLinks[Conduit.GetIndex()], OwnerClass);
		}
	}
}

void FSceneStateTemplateData::Reset()
{
	Tasks.Reset();
	TaskPrerequisites.Reset();
	TaskInstances.Reset();
	Functions.Reset();
	FunctionInstances.Reset();
	States.Reset();
	Conduits.Reset();
	ConduitLinks.Reset();
	EventHandlers.Reset();
	Transitions.Reset();
	TransitionLinks.Reset();
	TransitionParameters.Reset();
	StateMachines.Reset();
	BindingCollection.Reset();
	StateMachineIdToIndex.Reset();

#if WITH_EDITOR
	TaskMetadata.Reset();
	FunctionMetadata.Reset();
	StateMetadata.Reset();
	TransitionMetadata.Reset();
	StateNodeToIndex.Reset();
	StateMachineGraphToIndex.Reset();
	TaskNodeToIndex.Reset();
#endif
}

#if WITH_EDITOR
const FSceneState* FSceneStateTemplateData::FindStateFromNode(FObjectKey InStateNode) const
{
	const uint16* StateIndex = StateNodeToIndex.Find(InStateNode);
	if (StateIndex && States.IsValidIndex(*StateIndex))
	{
		return &States[*StateIndex];
	}
	return nullptr;
}

const FSceneStateTask* FSceneStateTemplateData::FindTaskFromNode(FObjectKey InTaskNode) const
{
	const uint16* TaskIndex = TaskNodeToIndex.Find(InTaskNode);
	if (TaskIndex && Tasks.IsValidIndex(*TaskIndex))
	{
		return Tasks[*TaskIndex].GetPtr<const FSceneStateTask>();
	}
	return nullptr;
}

void FSceneStateTemplateData::ForEachStateInstance(const TSharedRef<UE::SceneState::FExecutionContextRegistry>& InContextRegistry
	, FObjectKey InStateNode
	, TFunctionRef<void(const FSceneStateInstance&)> InFunctor) const
{
	const uint16* StateIndex = StateNodeToIndex.Find(InStateNode);
	if (!StateIndex)
	{
		return;
	}

	InContextRegistry->ForEachExecutionContext(
		[StateIndex, &InFunctor](const FSceneStateExecutionContext& InExecutionContext)
		{
			if (const FSceneStateInstance* StateInstance = InExecutionContext.FindStateInstance(*StateIndex))
			{
				InFunctor(*StateInstance);
			}
		});
}

void FSceneStateTemplateData::ForEachTaskInstance(const TSharedRef<UE::SceneState::FExecutionContextRegistry>& InContextRegistry, FObjectKey InTaskNode, TFunctionRef<void(const FSceneStateTaskInstance&)> InFunctor) const
{
	const uint16* TaskIndex = TaskNodeToIndex.Find(InTaskNode);
	if (!TaskIndex)
	{
		return;
	}

	InContextRegistry->ForEachExecutionContext(
		[TaskIndex, &InFunctor](const FSceneStateExecutionContext& InExecutionContext)
		{
			if (const FSceneStateTaskInstance* TaskInstance = InExecutionContext.FindTaskInstance(*TaskIndex).GetPtr<const FSceneStateTaskInstance>())
			{
				InFunctor(*TaskInstance);
			}
		});
}

void FSceneStateTemplateData::OnObjectsReinstanced(const TMap<UObject*, UObject*>& InReplacementMap)
{
	TSet<const UStruct*> Structs;
	Structs.Reserve(InReplacementMap.Num());

	bool bRequiresResolve = false;

	for (const TPair<UObject*, UObject*>& Pair : InReplacementMap)
	{
		if (const UObject* Replacement = Pair.Value)
		{
			if (Replacement->IsIn(OwnerClass))
			{
				bRequiresResolve = true;
				break;
			}
			Structs.Add(Replacement->GetClass());
		}
	}

	if (bRequiresResolve || BindingCollection.ContainsAnyStruct(Structs))
	{
		ResolveBindings();
	}
}

void FSceneStateTemplateData::OnStructsReinstanced(const UUserDefinedStruct& InStruct)
{
	TSet<const UStruct*> Structs;
	Structs.Add(&InStruct);

	if (BindingCollection.ContainsAnyStruct(Structs))
	{
		ResolveBindings();
	}
}
#endif
