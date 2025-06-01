// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewModels/NiagaraStatelessEmitterTemplateViewModel.h"

#include "Stateless/NiagaraStatelessEmitterTemplate.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "Stateless/NiagaraStatelessModule.h"

#include "UObject/UObjectGlobals.h"
#include "UObject/Package.h"
#include "Editor.h"

#define LOCTEXT_NAMESPACE "NiagaraStatelessEmitterTemplateViewModel"

FNiagaraStatelessEmitterTemplateViewModel::FNiagaraStatelessEmitterTemplateViewModel(UNiagaraStatelessEmitterTemplate* InEmitterTemplate)
	: EmitterTemplate(InEmitterTemplate)
{
	FObjectDuplicationParameters DuplicateParameters(InEmitterTemplate, GetTransientPackage());
	DuplicateParameters.FlagMask = InEmitterTemplate->GetFlags() & ~(RF_Standalone | RF_Public);
	DuplicateParameters.ApplyFlags = RF_Transactional | RF_Transient;
	EmitterTemplateForEdit.Reset(Cast<UNiagaraStatelessEmitterTemplate>(StaticDuplicateObjectEx(DuplicateParameters)));

	FEditorDelegates::PostUndoRedo.AddRaw(this, &FNiagaraStatelessEmitterTemplateViewModel::PostUndoRedo);
}

FNiagaraStatelessEmitterTemplateViewModel::~FNiagaraStatelessEmitterTemplateViewModel()
{
	FEditorDelegates::PostUndoRedo.RemoveAll(this);
}

void FNiagaraStatelessEmitterTemplateViewModel::PostUndoRedo()
{
	OnTemplateChangedDelegate.Broadcast();
}

void FNiagaraStatelessEmitterTemplateViewModel::NotifyPreChange(FProperty* PropertyAboutToChange)
{
}

void FNiagaraStatelessEmitterTemplateViewModel::NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged)
{
	EmitterTemplate->ModifyTemplate(EmitterTemplateForEdit.Get());
	OnTemplateChangedDelegate.Broadcast();
}

TConstArrayView<FNiagaraVariableBase> FNiagaraStatelessEmitterTemplateViewModel::GetOututputComponents() const
{
	return EmitterTemplate->GetOututputComponents();
}

TPair<ENiagaraStatelessFeatureMask, ENiagaraStatelessFeatureMask> FNiagaraStatelessEmitterTemplateViewModel::GetFeatureMaskRange() const
{
	ENiagaraStatelessFeatureMask MinMask = ENiagaraStatelessFeatureMask::All;
	ENiagaraStatelessFeatureMask MaxMask = ENiagaraStatelessFeatureMask::All;

	if (EmitterTemplate->GetSimulationShader().IsNull())
	{
		MinMask &= ~ENiagaraStatelessFeatureMask::ExecuteGPU;
		MaxMask &= ~ENiagaraStatelessFeatureMask::ExecuteGPU;
	}

	for (UClass* ModuleClass : EmitterTemplate->GetModules())
	{
		UNiagaraStatelessModule* Module = ModuleClass ? Cast<UNiagaraStatelessModule>(ModuleClass->GetDefaultObject()) : nullptr;
		if (Module == nullptr)
		{
			continue;
		}

		const ENiagaraStatelessFeatureMask ModuleMask = Module->GetFeatureMask();
		MinMask &= ModuleMask;
		if ( Module->CanDisableModule() == false )
		{
			MaxMask &= ModuleMask;
		}
	}

	return {MinMask, MaxMask};
}

#undef LOCTEXT_NAMESPACE
