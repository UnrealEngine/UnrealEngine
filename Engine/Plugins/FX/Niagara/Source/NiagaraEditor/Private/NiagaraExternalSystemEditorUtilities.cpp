// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraExternalSystemEditorUtilities.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "Stateless/NiagaraStatelessEmitterData.h"
#include "NiagaraSystemEditorData.h"
#include "NiagaraScriptMergeManager.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

#include "ScopedTransaction.h"

#define LOCTEXT_NAMESPACE "FNiagaraExternalSystemEditorUtilities"

FNiagaraEmitterHandle* FNiagaraExternalSystemEditorUtilities::GetEmitterHandle(UNiagaraSystem& System, FName EmitterName)
{
	for (FNiagaraEmitterHandle& EmitterHandle : System.GetEmitterHandles())
	{
		if (EmitterHandle.GetName() == EmitterName)
		{
			return &EmitterHandle;
		}
	}
	return nullptr;
}

FNiagaraEmitterHandle* FNiagaraExternalSystemEditorUtilities::GetEmitterHandle(UNiagaraSystem& System, const FGuid& EmitterId)
{
	for (FNiagaraEmitterHandle& EmitterHandle : System.GetEmitterHandles())
	{
		if (EmitterHandle.GetId() == EmitterId)
		{
			return &EmitterHandle;
		}
	}
	return nullptr;
}

void FNiagaraExternalSystemEditorUtilities::AddUserVariable(UNiagaraSystem& System, const FNiagaraVariableBase& Variable, const FNiagaraVariant& Variant, FString VariableDesc, FText TransactionDescription)
{
	if (!Variant.IsValid())
	{
		return;
	}

	const FScopedTransaction Transaction(TransactionDescription);
	System.Modify();

	System.GetExposedParameters().SetParameter_InternalUseOnly(Variable, Variant, true);

	if (UNiagaraScriptVariable* ScriptVariable = FNiagaraEditorUtilities::UserParameters::GetScriptVariableForUserParameter(Variable, System))
	{
		ScriptVariable->Metadata.Description = FText::FromString(VariableDesc);
	}
	FPropertyChangedEvent PropertyChangedEvent(nullptr, EPropertyChangeType::ValueSet);
	System.PostEditChangeProperty(PropertyChangedEvent);
}

void FNiagaraExternalSystemEditorUtilities::RemoveUserVariable(UNiagaraSystem& System, const FNiagaraVariableBase& Variable, FText TransactionDescription)
{
	const FScopedTransaction Transaction(TransactionDescription);
	System.Modify();

	System.GetExposedParameters().RemoveParameter(Variable);

	FPropertyChangedEvent PropertyChangedEvent(nullptr, EPropertyChangeType::ValueSet);
	System.PostEditChangeProperty(PropertyChangedEvent);
}

void FNiagaraExternalSystemEditorUtilities::GetUserVariableInfo(UNiagaraSystem& System, TArray<FNiagaraExternalSystemEditorUtilities::FUserVariableInfo>& OutVariableInfo)
{
	const FNiagaraUserRedirectionParameterStore& UserParamStore = System.GetExposedParameters();
	TArray<FNiagaraVariable> UserVariables;
	UserParamStore.GetUserParameters(UserVariables);

	OutVariableInfo.Reset(UserVariables.Num());
	for (const FNiagaraVariable& Var : UserVariables)
	{
		FNiagaraExternalSystemEditorUtilities::FUserVariableInfo& NewVarInfo = OutVariableInfo.AddDefaulted_GetRef();
		NewVarInfo.Variable = Var;
		const FNiagaraTypeDefinition& Type = Var.GetType();

		if (const FNiagaraVariableWithOffset* StoreVarWithOffset = UserParamStore.FindParameterVariable(Var))
		{
			if (Var.IsUObject())
			{
				NewVarInfo.Value.SetUObject(UserParamStore.GetUObject(StoreVarWithOffset->Offset));
			}
			else if (Var.IsDataInterface())
			{
				NewVarInfo.Value.SetDataInterface(UserParamStore.GetDataInterface(StoreVarWithOffset->Offset));
			}
			else
			{
				check(Var.GetSizeInBytes() == StoreVarWithOffset->GetSizeInBytes());
				int32 VarSize = Var.GetSizeInBytes();
				NewVarInfo.Value.SetBytes(UserParamStore.GetParameterData(StoreVarWithOffset->Offset, VarSize), VarSize);
			}
		}

		if (UNiagaraScriptVariable* ScriptVariable = FNiagaraEditorUtilities::UserParameters::GetScriptVariableForUserParameter(Var, System))
		{
			NewVarInfo.Description = ScriptVariable->Metadata.Description.ToString();
		}
	}
}

void FNiagaraExternalSystemEditorUtilities::GetSystemInfo(UNiagaraSystem& System, FSystemInfo& OutSystemInfo)
{
	OutSystemInfo.Emitters.Reset(System.GetEmitterHandles().Num());

	for (const FNiagaraEmitterHandle& EmitterHandle : System.GetEmitterHandles())
	{
		FText ErrorText;
		FEmitterInfo& NewInfo = OutSystemInfo.Emitters.AddDefaulted_GetRef();
		GetEmitterInfo(EmitterHandle, NewInfo);
	}
}

FName FNiagaraExternalSystemEditorUtilities::AddEmitterToSystem(UNiagaraSystem& System, UNiagaraEmitter& InEmitterToAdd, FText TransactionDescription)
{
	const FScopedTransaction Transaction(TransactionDescription);
	System.Modify();

	FGuid NewEmitterId = FNiagaraEditorUtilities::AddEmitterToSystem(System, InEmitterToAdd, InEmitterToAdd.GetExposedVersion().VersionGuid, true);
	if (FNiagaraEmitterHandle* EmitterHandle = GetEmitterHandle(System, NewEmitterId))
	{
		//Try to place emitter overview node in a sensible location.
		TArray<UNiagaraOverviewNode*> OverviewNodes;
		UNiagaraSystemEditorData* SystemEditorData = CastChecked<UNiagaraSystemEditorData>(System.GetEditorData(), ECastCheckedType::NullChecked);
		SystemEditorData->GetSystemOverviewGraph()->GetNodesOfClass<UNiagaraOverviewNode>(OverviewNodes);

		UNiagaraOverviewNode* RightMostNode = nullptr;
		UNiagaraOverviewNode* NewNode = nullptr;
		for (UNiagaraOverviewNode* OverviewNode : OverviewNodes)
		{
			if (OverviewNode->GetEmitterHandleGuid() == NewEmitterId)
			{
				NewNode = OverviewNode;
				continue;
			}
			if (RightMostNode == nullptr)
			{
				RightMostNode = OverviewNode;
				continue;
			}
			if (OverviewNode->NodePosX > RightMostNode->NodePosX)
			{
				RightMostNode = OverviewNode;
			}
		}
		if (NewNode)
		{
			FVector2D RightMostPos(0.0f);
			if (RightMostNode)
			{
				RightMostPos = FVector2D(RightMostNode->NodePosX, RightMostNode->NodePosY);
			}
			NewNode->NodePosX = RightMostPos.X + 300;
			NewNode->NodePosY = RightMostPos.Y;
		}

		System.OnSystemPostEditChange().Broadcast(&System);
		return EmitterHandle->GetName();
	}

	return NAME_None;
}

bool FNiagaraExternalSystemEditorUtilities::RemoveEmitterFromSystem(UNiagaraSystem& System, FName EmitterToRemove, FText TransactionDescription)
{
	if (FNiagaraEmitterHandle* EmitterHandle = GetEmitterHandle(System, EmitterToRemove))
	{
		TSet<FGuid> EmitterIdsToRemove;
		EmitterIdsToRemove.Add(EmitterHandle->GetId());
		FNiagaraEditorUtilities::KillSystemInstances(System);

		const FScopedTransaction Transaction(TransactionDescription);
		System.Modify();

		System.RemoveEmitterHandlesById(EmitterIdsToRemove);

		FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
		FNiagaraStackGraphUtilities::RebuildEmitterNodes(System);
		UNiagaraSystemEditorData* SystemEditorData = CastChecked<UNiagaraSystemEditorData>(System.GetEditorData(), ECastCheckedType::NullChecked);
		SystemEditorData->SynchronizeOverviewGraphWithSystem(System);

		System.OnSystemPostEditChange().Broadcast(&System);

		return true;
	}
	return false;
}

void FNiagaraExternalSystemEditorUtilities::GetEmitterInfo(const FNiagaraEmitterHandle& EmitterHandle, FEmitterInfo& OutEmitterInfo)
{
	OutEmitterInfo.Name = EmitterHandle.GetName();
	OutEmitterInfo.Id = EmitterHandle.GetId();
	OutEmitterInfo.EmitterMode = EmitterHandle.GetEmitterMode();
	if (EmitterHandle.GetEmitterMode() == ENiagaraEmitterMode::Stateless)
	{
		if (const UNiagaraStatelessEmitter* StatelessEmitter = EmitterHandle.GetStatelessEmitter())
		{
			if (const FNiagaraStatelessEmitterDataPtr EmitterData = StatelessEmitter ? StatelessEmitter->GetEmitterData() : nullptr)
			{
				OutEmitterInfo.bLocalSpace = true;
				OutEmitterInfo.bDeterministic = EmitterData->bDeterministic;
				OutEmitterInfo.SimTarget = ENiagaraSimTarget::GPUComputeSim;
			}
		}		
	}
	else
	{
		const FVersionedNiagaraEmitterData* VersionedData = EmitterHandle.GetEmitterData();
		if (VersionedData)
		{
			OutEmitterInfo.bLocalSpace = VersionedData->bLocalSpace;
			OutEmitterInfo.bDeterministic = VersionedData->bDeterminism;
			OutEmitterInfo.SimTarget = VersionedData->SimTarget;
		}
	}
}

bool FNiagaraExternalSystemEditorUtilities::GetEmitterInfo(UNiagaraSystem& System, FName EmitterName, FEmitterInfo& OutEmitterInfo, FText& OutErrorMessage)
{
	if (FNiagaraEmitterHandle* EmitterHandle = GetEmitterHandle(System, EmitterName))
	{
		GetEmitterInfo(*EmitterHandle, OutEmitterInfo);
		return true;
	}
	OutErrorMessage = LOCTEXT("InvalidEmitter", "An emitter with this name does not exist on this System.");
	return false;
}

bool FNiagaraExternalSystemEditorUtilities::SetEmitterName(UNiagaraSystem& System, FName EmitterName, FName Name, FText TransactionDescription, FText& OutErrorMessage)
{
	if (FNiagaraEmitterHandle* EmitterHandle = GetEmitterHandle(System, EmitterName))
	{
		const FScopedTransaction Transaction(TransactionDescription);
		System.Modify();
		EmitterHandle->SetName(Name, System);
		System.OnSystemPostEditChange().Broadcast(&System);
		return true;
	}
	OutErrorMessage = LOCTEXT("InvalidEmitter", "An emitter with this name does not exist on this System.");
	return false;
}

bool FNiagaraExternalSystemEditorUtilities::SetEmitterLocalSpace(UNiagaraSystem& System, FName EmitterName, bool bLocalSpace, FText TransactionDescription, FText& OutErrorMessage)
{
	if (FNiagaraEmitterHandle* EmitterHandle = GetEmitterHandle(System, EmitterName))
	{
		const FScopedTransaction Transaction(TransactionDescription);
		System.Modify();
		if (EmitterHandle->GetEmitterMode() == ENiagaraEmitterMode::Stateless)
		{
			OutErrorMessage = LOCTEXT("SetStatelessLocalSpace", "Stateless Emitters are always local space.");
		}
		else
		{
			FVersionedNiagaraEmitterData* VersionedData = EmitterHandle->GetEmitterData();
			if (VersionedData)
			{
				VersionedData->bLocalSpace = bLocalSpace;
			}
		}
		System.OnSystemPostEditChange().Broadcast(&System);
		return true;
	}
	OutErrorMessage = LOCTEXT("InvalidEmitter", "An emitter with this name does not exist on this System.");
	return false;
}

bool FNiagaraExternalSystemEditorUtilities::SetEmitterDeterministic(UNiagaraSystem& System, FName EmitterName, bool bDeterministic, FText TransactionDescription, FText& OutErrorMessage)
{
	if (FNiagaraEmitterHandle* EmitterHandle = GetEmitterHandle(System, EmitterName))
	{
		const FScopedTransaction Transaction(TransactionDescription);
		System.Modify();
		if (EmitterHandle->GetEmitterMode() == ENiagaraEmitterMode::Stateless)
		{
			OutErrorMessage = LOCTEXT("SetStatelessDeterministic", "Modiftying this value for stateless emitters is not currently supported.");
		}
		else
		{
			FVersionedNiagaraEmitterData* VersionedData = EmitterHandle->GetEmitterData();
			if (VersionedData)
			{
				VersionedData->bDeterminism = bDeterministic;
			}
		}
		System.OnSystemPostEditChange().Broadcast(&System);
		return true;
	}
	OutErrorMessage = LOCTEXT("InvalidEmitter", "An emitter with this name does not exist on this System.");
	return false;
}
bool FNiagaraExternalSystemEditorUtilities::SetEmitterSimTarget(UNiagaraSystem& System, FName EmitterName, ENiagaraSimTarget SimTarget, FText TransactionDescription, FText& OutErrorMessage)
{
	if (FNiagaraEmitterHandle* EmitterHandle = GetEmitterHandle(System, EmitterName))
	{
		const FScopedTransaction Transaction(TransactionDescription);
		System.Modify();
		if (EmitterHandle->GetEmitterMode() == ENiagaraEmitterMode::Stateless)
		{
			OutErrorMessage = LOCTEXT("SetStatelessSimTarget", "Stateless Emitters determine their own Sim Target.");
		}
		else
		{
			FVersionedNiagaraEmitterData* VersionedData = EmitterHandle->GetEmitterData();
			if (VersionedData)
			{
				VersionedData->SimTarget = SimTarget;
			}
		}
		System.OnSystemPostEditChange().Broadcast(&System);
		return true;
	}
	OutErrorMessage = LOCTEXT("InvalidEmitter", "An emitter with this name does not exist on this System.");
	return false;
}

#undef LOCTEXT_NAMESPACE
