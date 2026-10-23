// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetOperations/NiagaraSystemAssetOperations.h"

#include "Math/Vector.h"
#include "NiagaraCommon.h"
#include "NiagaraDataInterface.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterEditorData.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraScriptMergeManager.h"
#include "NiagaraSystemEditorData.h"
#include "UObject/UObjectGlobals.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "NiagaraSystem.h"
#include "NiagaraTypes.h"
#include "NiagaraUserRedirectionParameterStore.h"
#include "NiagaraVariant.h"
#include "ScopedTransaction.h"

#define LOCTEXT_NAMESPACE "NiagaraSystemAssetOperations"

namespace UE::Niagara::AssetOperations
{

FOnEmitterRenamed& OnEmitterRenamed()
{
	static FOnEmitterRenamed Delegate;
	return Delegate;
}

FOnEmitterEnabledChanged& OnEmitterEnabledChanged()
{
	static FOnEmitterEnabledChanged Delegate;
	return Delegate;
}

FGuid AddEmitter(UNiagaraSystem& System, UNiagaraEmitter& Emitter, FGuid EmitterVersion, bool bCreateCopy, bool bShouldTransact)
{
	// Kill all system instances before modifying the emitter handle list to prevent accessing deleted data.
	FNiagaraEditorUtilities::KillSystemInstances(System);

	const FScopedTransaction AddTransaction(LOCTEXT("AddEmitter", "Add emitter"), bShouldTransact);
	System.Modify();

	TSet<FName> EmitterHandleNames;
	for (const FNiagaraEmitterHandle& EmitterHandle : System.GetEmitterHandles())
	{
		EmitterHandleNames.Add(EmitterHandle.GetName());
	}

	UNiagaraSystemEditorData* SystemEditorData = CastChecked<UNiagaraSystemEditorData>(System.GetEditorData(), ECastCheckedType::NullChecked);
	FNiagaraEmitterHandle EmitterHandle;
	if (SystemEditorData->GetOwningSystemIsPlaceholder() == false)
	{
		// FNiagaraUtilities::GetUniqueName will produce a unique emitter name (i.e. Empty -> Empty001 -> Empty002, etc)
		// but it will not produce a unique number so if that UObject is already taken by another object type we need to find a unique number
		// The number is not important to the stack / emitter name as it's not displayed but is important to avoid colliding between UNiagaraEmitter and UNiagaraStatelessEmitter types
		FName EmitterName = FNiagaraUtilities::GetUniqueName(Emitter.GetFName(), EmitterHandleNames);
		while (FindObjectFast<UObject>(&System, EmitterName))
		{
			EmitterName.SetNumber(EmitterName.GetNumber() + 1);
		}

		EmitterHandle = System.AddEmitterHandle(Emitter, EmitterName, EmitterVersion);
	}
	else if (bCreateCopy)
	{
		// When editing an emitter asset we add the emitter as a duplicate so that the parent emitter is duplicated, but it's parent emitter
		// information is maintained.
		checkf(System.GetNumEmitters() == 0, TEXT("Can not add multiple emitters to a system being edited in emitter asset mode."));
		FNiagaraEmitterHandle TemporaryEmitterHandle(Emitter, EmitterVersion);
		EmitterHandle = System.DuplicateEmitterHandle(TemporaryEmitterHandle, *Emitter.GetUniqueEmitterName());
	}
	else
	{
		EmitterHandle = FNiagaraEmitterHandle(Emitter, EmitterVersion);
		System.AddEmitterHandleDirect(EmitterHandle);		
	}

	// We only want to use the default view state when actually adding an emitter to a system asset, not when opening up an emitter which adds said emitter to a transient system
	if (SystemEditorData->GetOwningSystemIsPlaceholder() == false)
	{
		FVersionedNiagaraEmitterData* EmitterData = EmitterHandle.GetEmitterData();
		UNiagaraEmitterEditorData* EmitterEditorData = EmitterData ? Cast<UNiagaraEmitterEditorData>(EmitterData->GetEditorData()) : nullptr;
		if (EmitterEditorData)
		{
			EmitterEditorData->SetShowSummaryView(Emitter.GetEmitterData(EmitterVersion)->AddEmitterDefaultViewState == ENiagaraEmitterDefaultSummaryState::Summary ? true : false);
		}
	}
	
	FNiagaraStackGraphUtilities::RebuildEmitterNodes(System);
	SystemEditorData->SynchronizeOverviewGraphWithSystem(System);

	return EmitterHandle.GetId();
}

void DeleteEmitters(UNiagaraSystem& System, const TSet<FGuid>& EmitterHandleIds, bool bShouldTransact)
{
	// Kill all system instances before modifying the emitter handle list to prevent accessing deleted data.
	FNiagaraEditorUtilities::KillSystemInstances(System);

	const FScopedTransaction DeleteTransaction(EmitterHandleIds.Num() == 1
		? LOCTEXT("DeleteEmitter", "Delete emitter")
		: LOCTEXT("DeleteEmitters", "Delete emitters"), bShouldTransact);

	System.Modify();
	System.RemoveEmitterHandlesById(EmitterHandleIds);

	FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
	FNiagaraStackGraphUtilities::RebuildEmitterNodes(System);
	UNiagaraSystemEditorData* SystemEditorData = CastChecked<UNiagaraSystemEditorData>(System.GetEditorData(), ECastCheckedType::NullChecked);
	SystemEditorData->SynchronizeOverviewGraphWithSystem(System);
}

bool SetEmitterEnabled(UNiagaraSystem& System, const FGuid& EmitterHandleId, bool bEnabled, bool bRequestRecompile, bool bShouldTransact)
{
	for (FNiagaraEmitterHandle& EmitterHandle : System.GetEmitterHandles())
	{
		if (EmitterHandle.GetId() == EmitterHandleId)
		{
			if (EmitterHandle.GetIsEnabled() == bEnabled)
			{
				return false;
			}
			FScopedTransaction ScopedTransaction(LOCTEXT("SetEmitterEnabled", "Change emitter enabled state"), bShouldTransact);
			System.Modify();
			EmitterHandle.SetIsEnabled(bEnabled, System, bRequestRecompile);
			OnEmitterEnabledChanged().Broadcast(System, EmitterHandleId);
			return true;
		}
	}
	return false;
}

bool RenameEmitter(UNiagaraSystem& System, const FGuid& EmitterHandleId, FName NewName, bool bShouldTransact)
{
	for (FNiagaraEmitterHandle& EmitterHandle : System.GetEmitterHandles())
	{
		if (EmitterHandle.GetId() == EmitterHandleId)
		{
			if (EmitterHandle.GetName().IsEqual(NewName, ENameCase::CaseSensitive, false))
			{
				return false;
			}
			FScopedTransaction ScopedTransaction(LOCTEXT("RenameEmitter", "Edit emitter name"), bShouldTransact);
			System.Modify();
			EmitterHandle.SetName(NewName, System);
			OnEmitterRenamed().Broadcast(System, EmitterHandleId);
			return true;
		}
	}
	return false;
}

void AddUserParameter(UNiagaraSystem& System, const FNiagaraVariableBase& UserParameter, bool bShouldTransact)
{
	const FScopedTransaction Transaction(LOCTEXT("AddUserParameter", "Add user parameter"), bShouldTransact);
	System.Modify();
	System.GetExposedParameters().AddParameter(UserParameter);
}

bool SetUserParameterDefaultValue(UNiagaraSystem& System, const FNiagaraVariableBase& UserParameter,
	const FNiagaraVariant& DefaultValue, bool bShouldTransact)
{
	int32 ParameterOffset = System.GetExposedParameters().IndexOf(UserParameter);
	if (ParameterOffset == INDEX_NONE)
	{
		return false;
	}

	const FNiagaraTypeDefinition& ParameterType = UserParameter.GetType();
	if (ParameterType.IsDataInterface()
		&& (DefaultValue.GetDataInterface() == nullptr || DefaultValue.GetDataInterface()->GetClass() != ParameterType.GetClass()))
	{
		return false;
	}
	if (ParameterType.GetStruct() != nullptr && DefaultValue.GetNumBytes() != ParameterType.GetSize())
	{
		return false;
	}

	FScopedTransaction Transaction(LOCTEXT("SetUserParameterDefaultValue", "Set user parameter default"), bShouldTransact);
	System.Modify();
	if (ParameterType.IsDataInterface())
	{
		UNiagaraDataInterface* DataInterface = System.GetExposedParameters().GetDataInterface(ParameterOffset);
		DataInterface->Modify();
		DefaultValue.GetDataInterface()->CopyTo(DataInterface);
	}
	else if (ParameterType.IsUObject())
	{
		System.GetExposedParameters().SetUObject(DefaultValue.GetUObject(), ParameterOffset);
	}
	else
	{
		if (UserParameter.GetType() == FNiagaraTypeDefinition::GetPositionDef() && DefaultValue.GetNumBytes() == sizeof(FVector))
		{
			const FVector* PositionVector = reinterpret_cast<const FVector*>(DefaultValue.GetBytes());
			System.GetExposedParameters().SetPositionParameterValue(*PositionVector, UserParameter.GetName());
		}
		else
		{
			System.GetExposedParameters().SetParameterData(DefaultValue.GetBytes(), ParameterOffset, DefaultValue.GetNumBytes());
		}
	}
	return true;
}

}

#undef LOCTEXT_NAMESPACE
