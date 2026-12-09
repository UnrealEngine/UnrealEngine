// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ViewModels/NiagaraStatelessEmitterTemplateViewModel.h"

#include "Stateless/NiagaraStatelessEmitterTemplate.h"
#include "Stateless/NiagaraStatelessEmitterTranslator.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "Stateless/NiagaraStatelessModule.h"

#include "ScopedTransaction.h"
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

	BuildOutputVariables();
}

FNiagaraStatelessEmitterTemplateViewModel::~FNiagaraStatelessEmitterTemplateViewModel()
{
	FEditorDelegates::PostUndoRedo.RemoveAll(this);
}

void FNiagaraStatelessEmitterTemplateViewModel::PostUndoRedo(TConstArrayView<UObject*> Objects)
{
	BuildOutputVariables();
	OnTemplateChangedDelegate.Broadcast();
}

void FNiagaraStatelessEmitterTemplateViewModel::NotifyPreChange(FProperty* PropertyAboutToChange)
{
}

void FNiagaraStatelessEmitterTemplateViewModel::NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged)
{
	EmitterTemplate->ModifyTemplate(EmitterTemplateForEdit.Get());

	BuildOutputVariables();

	OnTemplateChangedDelegate.Broadcast();
}

TConstArrayView<FNiagaraStatelessEmitterTemplateViewModel::FOutputVariable> FNiagaraStatelessEmitterTemplateViewModel::GetOututputVariables() const
{
	return OutputVariables;
}

TPair<ENiagaraStatelessFeatureMask, ENiagaraStatelessFeatureMask> FNiagaraStatelessEmitterTemplateViewModel::GetFeatureMaskRange() const
{
	ENiagaraStatelessFeatureMask MinMask = ENiagaraStatelessFeatureMask::All;
	ENiagaraStatelessFeatureMask MaxMask = ENiagaraStatelessFeatureMask::All;

	if (!EmitterTemplate->HasComputeShader())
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

FString FNiagaraStatelessEmitterTemplateViewModel::GenerateComputeTemplateHLSL() const
{
	FString HlslOutput;
	FNiagaraStatelessEmitterTranslator::TranslateToCompute(HlslOutput, EmitterTemplate.Get());
	return MoveTemp(HlslOutput);
}

void FNiagaraStatelessEmitterTemplateViewModel::AddModule(UClass* ModuleClass)
{
	InsertModule(ModuleClass, INDEX_NONE);
}

void FNiagaraStatelessEmitterTemplateViewModel::InsertModule(UClass* ModuleClass, int32 Index)
{
	if (ModuleClass == nullptr || !ModuleClass->IsChildOf(UNiagaraStatelessModule::StaticClass()))
	{
		return;
	}
	const FScopedTransaction Transaction(LOCTEXT("AddModuleTransaction", "Add Stateless Module"));
	EmitterTemplateForEdit->Modify();
	TArray<TObjectPtr<UClass>>& Modules = EmitterTemplateForEdit->GetMutableModules();
	Modules.Insert(ModuleClass, Index >= 0 && Index <= Modules.Num() ? Index : Modules.Num());

	FPropertyChangedEvent Event(nullptr, EPropertyChangeType::ArrayAdd);
	NotifyPostChange(Event, nullptr);
}

void FNiagaraStatelessEmitterTemplateViewModel::RemoveModuleAt(int32 Index)
{
	TArray<TObjectPtr<UClass>>& Modules = EmitterTemplateForEdit->GetMutableModules();
	if (!Modules.IsValidIndex(Index))
	{
		return;
	}
	const FScopedTransaction Transaction(LOCTEXT("RemoveModuleTransaction", "Remove Stateless Module"));
	EmitterTemplateForEdit->Modify();
	Modules.RemoveAt(Index);

	FPropertyChangedEvent Event(nullptr, EPropertyChangeType::ArrayRemove);
	NotifyPostChange(Event, nullptr);
}

void FNiagaraStatelessEmitterTemplateViewModel::MoveModule(int32 FromIndex, int32 ToIndex)
{
	TArray<TObjectPtr<UClass>>& Modules = EmitterTemplateForEdit->GetMutableModules();
	if (!Modules.IsValidIndex(FromIndex) || !Modules.IsValidIndex(ToIndex) || FromIndex == ToIndex)
	{
		return;
	}
	const FScopedTransaction Transaction(LOCTEXT("MoveModuleTransaction", "Move Stateless Module"));
	EmitterTemplateForEdit->Modify();
	TObjectPtr<UClass> Module = Modules[FromIndex];
	Modules.RemoveAt(FromIndex);
	Modules.Insert(Module, ToIndex);

	FPropertyChangedEvent Event(nullptr, EPropertyChangeType::ArrayMove);
	NotifyPostChange(Event, nullptr);
}

void FNiagaraStatelessEmitterTemplateViewModel::BuildOutputVariables()
{
	auto FindOrAddOutputVariable =
		[this](const FNiagaraVariableBase& Variable) -> FOutputVariable&
		{
			for (FOutputVariable& Existing : OutputVariables)
			{
				if (Existing.Variable == Variable)
				{
					return Existing;
				}
			}
			FOutputVariable& NewOutput = OutputVariables.AddDefaulted_GetRef();
			NewOutput.Variable = Variable;
			return NewOutput;
		};

	// Gather output variables
	OutputVariables.Reset();
	for (const FNiagaraVariableBase& Variable : EmitterTemplate->GetImplicitVariables())
	{
		FOutputVariable& Output = FindOrAddOutputVariable(Variable);
		Output.bIsImplicit = true;
	}

	for (const FNiagaraVariableBase& Variable : EmitterTemplate->GetModuleVariables())
	{
		FOutputVariable& Output = FindOrAddOutputVariable(Variable);
		Output.bIsModule = true;
	}

	for (const FNiagaraVariableBase& Variable : EmitterTemplate->GetShaderOutputVariables())
	{
		FOutputVariable& Output = FindOrAddOutputVariable(Variable);
		Output.bIsShader = true;
	}

	Algo::Sort(
		OutputVariables,
		[](const FOutputVariable& Lhs, const FOutputVariable& Rhs)
		{
			return Lhs.Variable.GetName().LexicalLess(Rhs.Variable.GetName());
		}
	);
}

#undef LOCTEXT_NAMESPACE
