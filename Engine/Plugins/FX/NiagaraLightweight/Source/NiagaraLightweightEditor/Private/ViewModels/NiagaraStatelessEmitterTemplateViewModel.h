// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Stateless/NiagaraStatelessCommon.h"

#include "Misc/NotifyHook.h"
#include "UObject/StrongObjectPtr.h"

class UNiagaraStatelessEmitterTemplate;

class FNiagaraStatelessEmitterTemplateViewModel : public TSharedFromThis<FNiagaraStatelessEmitterTemplateViewModel>, public FNotifyHook
{
public:
	struct FOutputVariable
	{
		FNiagaraVariableBase	Variable;
		bool					bIsImplicit = false;
		bool					bIsModule = false;
		bool					bIsShader = false;
	};

	DECLARE_MULTICAST_DELEGATE(FOnTemplateChanged)

	explicit FNiagaraStatelessEmitterTemplateViewModel(UNiagaraStatelessEmitterTemplate* EmitterTemplate);
	virtual ~FNiagaraStatelessEmitterTemplateViewModel();

	void PostUndoRedo(TConstArrayView<UObject*> Objects);

	//- Begin: FNotifyHook
	virtual void NotifyPreChange(FProperty* PropertyAboutToChange) override;
	virtual void NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged) override;
	//- End: FNotifyHook

	UNiagaraStatelessEmitterTemplate* GetTemplateForEdit() { return EmitterTemplateForEdit.Get(); }
	UNiagaraStatelessEmitterTemplate* GetSourceTemplate() const { return EmitterTemplate.Get(); }
	TConstArrayView<FOutputVariable> GetOututputVariables() const;
	TPair<ENiagaraStatelessFeatureMask, ENiagaraStatelessFeatureMask> GetFeatureMaskRange() const;

	FString GenerateComputeTemplateHLSL() const;

	// Module list mutations — all wrap Modify()/transaction and trigger the same update path as a property edit.
	void AddModule(UClass* ModuleClass);
	void InsertModule(UClass* ModuleClass, int32 Index);
	void RemoveModuleAt(int32 Index);
	void MoveModule(int32 FromIndex, int32 ToIndex);

	FOnTemplateChanged& OnTemplateChanged() { return OnTemplateChangedDelegate; }

private:
	void BuildOutputVariables();

private:
	TStrongObjectPtr<UNiagaraStatelessEmitterTemplate>	EmitterTemplate;
	TStrongObjectPtr<UNiagaraStatelessEmitterTemplate>	EmitterTemplateForEdit;
	TArray<FOutputVariable>								OutputVariables;
	FOnTemplateChanged									OnTemplateChangedDelegate;
};
