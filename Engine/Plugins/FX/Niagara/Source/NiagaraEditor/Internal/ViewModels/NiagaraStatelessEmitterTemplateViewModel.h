// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Stateless/NiagaraStatelessCommon.h"

#include "Misc/NotifyHook.h"
#include "UObject/StrongObjectPtr.h"

class UNiagaraStatelessEmitterTemplate;

class FNiagaraStatelessEmitterTemplateViewModel : public TSharedFromThis<FNiagaraStatelessEmitterTemplateViewModel>, public FNotifyHook
{
public:
	DECLARE_MULTICAST_DELEGATE(FOnTemplateChanged)

	explicit FNiagaraStatelessEmitterTemplateViewModel(UNiagaraStatelessEmitterTemplate* EmitterTemplate);
	virtual ~FNiagaraStatelessEmitterTemplateViewModel();

	void PostUndoRedo();

	//- Begin: FNotifyHook
	virtual void NotifyPreChange(FProperty* PropertyAboutToChange) override;
	virtual void NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged) override;
	//- End: FNotifyHook

	UNiagaraStatelessEmitterTemplate* GetTemplateForEdit() { return EmitterTemplateForEdit.Get(); }
	TConstArrayView<FNiagaraVariableBase> GetOututputComponents() const;
	TPair<ENiagaraStatelessFeatureMask, ENiagaraStatelessFeatureMask> GetFeatureMaskRange() const;

	FOnTemplateChanged& OnTemplateChanged() { return OnTemplateChangedDelegate; }

private:
	TStrongObjectPtr<UNiagaraStatelessEmitterTemplate>	EmitterTemplate;
	TStrongObjectPtr<UNiagaraStatelessEmitterTemplate>	EmitterTemplateForEdit;
	FOnTemplateChanged									OnTemplateChangedDelegate;
};
