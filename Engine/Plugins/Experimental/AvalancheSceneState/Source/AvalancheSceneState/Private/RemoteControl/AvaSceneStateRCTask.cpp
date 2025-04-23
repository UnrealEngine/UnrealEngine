// Copyright Epic Games, Inc. All Rights Reserved.

#include "RemoteControl/AvaSceneStateRCTask.h"
#include "AvaSceneStateLog.h"
#include "AvaSceneStateUtils.h"
#include "Controller/RCController.h"
#include "IAvaSceneInterface.h"
#include "RCVirtualPropertyContainer.h"
#include "RemoteControlPreset.h"
#include "SceneStateBindingDesc.h"
#include "SceneStateBindingUtils.h"
#include "SceneStateExecutionContext.h"
#include "UObject/PropertyAccessUtil.h"

FAvaSceneStateRCTask::FAvaSceneStateRCTask()
{
	SetFlags(ESceneStateTaskFlags::HasBindingExtension);
}

#if WITH_EDITOR
const UScriptStruct* FAvaSceneStateRCTask::OnGetTaskInstanceType() const
{
	return FInstanceDataType::StaticStruct();
}

void FAvaSceneStateRCTask::OnBuildTaskInstance(UObject* InOuter, FStructView InTaskInstance) const
{
	FInstanceDataType& Instance = InTaskInstance.Get<FInstanceDataType>();

	const FGuid OldControllerValuesId = Instance.ControllerValuesId;
	Instance.ControllerValuesId = FGuid::NewGuid();

	UE::SceneState::HandleStructIdChanged(*InOuter, OldControllerValuesId, Instance.ControllerValuesId);
}
#endif

const FSceneStateTaskBindingExtension* FAvaSceneStateRCTask::OnGetBindingExtension() const
{
	return &Binding;
}

void FAvaSceneStateRCTask::OnStart(const FSceneStateExecutionContext& InContext, FStructView InTaskInstance) const
{
	ON_SCOPE_EXIT
	{
		Finish(InContext, InTaskInstance);
	};

	FInstanceDataType& Instance = InTaskInstance.Get<FInstanceDataType>();

	const UPropertyBag* SourcePropertyBag = Instance.ControllerValues.GetPropertyBagStruct();
	const uint8* SourceValuesMemory = Instance.ControllerValues.GetValue().GetMemory();
	if (!SourcePropertyBag)
	{
		UE_LOG(LogAvaSceneState, Warning, TEXT("[%s] No valid source data to copy from!"), *InContext.GetExecutionContextName());
		return;
	}

	URemoteControlPreset* Preset;
	FStructView TargetControllerDataView;
	if (!GetControllerDataView(InContext, TargetControllerDataView, Preset))
	{
		return;
	}

	// At most, each entry in the source property bag will copy to a controller
	TArray<URCController*> ModifiedControllers;
	ModifiedControllers.Reserve(Instance.ControllerValues.GetNumPropertiesInBag());

	for (const FPropertyBagPropertyDesc& SourcePropertyDesc : SourcePropertyBag->GetPropertyDescs())
	{
		if (!SourcePropertyDesc.CachedProperty)
		{
			UE_LOG(LogAvaSceneState, Warning, TEXT("[%s] Property '%s' was not invalid in the controller values!")
				, *InContext.GetExecutionContextName()
				, *SourcePropertyDesc.Name.ToString());
			continue;
		}

		const FAvaSceneStateRCControllerMapping* ControllerMapping = Instance.ControllerMappings.FindByKey(SourcePropertyDesc.ID);
		if (!ControllerMapping)
		{
			UE_LOG(LogAvaSceneState, Warning, TEXT("[%s] Property '%s' was not found in the controller mappings!")
				, *InContext.GetExecutionContextName()
				, *SourcePropertyDesc.Name.ToString());
			continue;
		}

		URCController* const Controller = Cast<URCController>(ControllerMapping->TargetController.FindController(Preset));
		if (!Controller)
		{
			UE_LOG(LogAvaSceneState, Warning, TEXT("[%s] Controller '%s' was not found in preset '%s'!")
				, *InContext.GetExecutionContextName()
				, *SourcePropertyDesc.Name.ToString()
				, *Preset->GetName());
			continue;
		}

		FProperty* const TargetProperty = Controller->GetProperty();
		if (!ensure(TargetProperty) || !TargetProperty->SameType(SourcePropertyDesc.CachedProperty))
		{
			UE_LOG(LogAvaSceneState, Warning, TEXT("[%s] Controller '%s' type mismatch in preset '%s'")
				, *InContext.GetExecutionContextName()
				, *Controller->DisplayName.ToString()
				, *Preset->GetName());
			continue;
		}

		const void* SourceData = SourcePropertyDesc.CachedProperty->ContainerPtrToValuePtr<void>(SourceValuesMemory);
		void* TargetData = TargetProperty->ContainerPtrToValuePtr<void>(TargetControllerDataView.GetMemory());

		TargetProperty->CopyCompleteValue(TargetData, SourceData);
		ModifiedControllers.AddUnique(Controller);
	}

	TSet<FGuid> ModifiedControllerIds;
	ModifiedControllerIds.Reserve(ModifiedControllers.Num());

	for (URCController* Controller : ModifiedControllers)
	{
		Controller->OnModifyPropertyValue();
		ModifiedControllerIds.Add(Controller->Id);
	}

	Preset->OnControllerModified().Broadcast(Preset, ModifiedControllerIds);
}

bool FAvaSceneStateRCTask::GetControllerDataView(const FSceneStateExecutionContext& InContext, FStructView& OutControllerView, URemoteControlPreset*& OutPreset) const
{
	const IAvaSceneInterface* const SceneInterface = UE::AvaSceneState::FindSceneInterface(InContext);
	if (!SceneInterface)
	{
		return false;
	}

	OutPreset = SceneInterface->GetRemoteControlPreset();
	if (!OutPreset)
	{
		UE_LOG(LogAvaSceneState, Warning, TEXT("[%s] Failed to find Remote Control Preset in Scene!"), *InContext.GetExecutionContextName());
		return false;
	}

	URCVirtualPropertyContainerBase* const ControllerContainer = OutPreset->GetControllerContainer();
	if (!ControllerContainer)
	{
		UE_LOG(LogAvaSceneState, Warning, TEXT("[%s] Failed to find Remote Control Preset in Scene!"), *InContext.GetExecutionContextName());
		return false;
	}

	OutControllerView = ControllerContainer->GetPropertyBagMutableValue();
	return OutControllerView.IsValid();
}
