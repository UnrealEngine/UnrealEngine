// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewModels/NiagaraUserParameterPanelViewModel.h"

#include "NiagaraTrace.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "CoreMinimal.h"
#include "ViewModels/NiagaraSystemViewModel.h"

template<> TMap<UNiagaraSystem*, TArray<FNiagaraUserParameterPanelViewModel*>> TNiagaraViewModelManager<UNiagaraSystem, FNiagaraUserParameterPanelViewModel>::ObjectsToViewModels{};

FNiagaraUserParameterPanelViewModel::~FNiagaraUserParameterPanelViewModel()
{
	TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(FNiagaraUserParameterPanelViewModel::~FNiagaraUserParameterPanelViewModel, NiagaraChannel);

	UnregisterViewModelWithMap(RegisteredHandle);
}

void FNiagaraUserParameterPanelViewModel::Initialize(TSharedRef<FNiagaraSystemViewModel> InSystemViewModel)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(FNiagaraUserParameterPanelViewModel::Initialize, NiagaraChannel);

	SystemViewModelWeak = InSystemViewModel;
	RegisteredHandle = RegisterViewModelWithMap(&(SystemViewModelWeak.Pin()->GetSystem()), this);
}

void FNiagaraUserParameterPanelViewModel::Refresh() const
{
	TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(FNiagaraUserParameterPanelViewModel::Refresh, NiagaraChannel);

	OnRefreshRequestedDelegate.ExecuteIfBound();
}
