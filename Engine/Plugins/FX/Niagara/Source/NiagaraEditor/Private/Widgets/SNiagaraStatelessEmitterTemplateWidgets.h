// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Templates/SharedPointer.h"

class FNiagaraStatelessEmitterTemplateViewModel;
class SGridPanel;

/////////////////////////////////////////////////////////////////////////////////////////////////////////////// 

class SNiagaraStatelessEmitterTemplateModules : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraStatelessEmitterTemplateModules) {}
		SLATE_ARGUMENT(TSharedPtr<FNiagaraStatelessEmitterTemplateViewModel>, ViewModel)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	TSharedPtr<FNiagaraStatelessEmitterTemplateViewModel> ViewModel;
};

/////////////////////////////////////////////////////////////////////////////////////////////////////////////// 

class SNiagaraStatelessEmitterTemplateFeatures : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraStatelessEmitterTemplateFeatures) {}
		SLATE_ARGUMENT(TSharedPtr<FNiagaraStatelessEmitterTemplateViewModel>, ViewModel)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	void OnRebuildWidget();

private:
	TSharedPtr<FNiagaraStatelessEmitterTemplateViewModel>	ViewModel;
	TSharedPtr<SGridPanel>									GridPanel;
};

/////////////////////////////////////////////////////////////////////////////////////////////////////////////// 

class SNiagaraStatelessEmitterTemplateOutputVariables : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraStatelessEmitterTemplateOutputVariables) {}
		SLATE_ARGUMENT(TSharedPtr<FNiagaraStatelessEmitterTemplateViewModel>, ViewModel)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	void OnRebuildWidget();

private:
	TSharedPtr<FNiagaraStatelessEmitterTemplateViewModel>	ViewModel;
	TSharedPtr<SGridPanel>									GridPanel;
};

