// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewModels/Stack/NiagaraStackRenderersOwner.h"

#include "AssetOperations/NiagaraRendererAssetOperations.h"

#include "NiagaraTrace.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "Framework/Notifications/NotificationManager.h"
#include "NiagaraEditorModule.h"
#include "NiagaraEditorStyle.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraScriptMergeManager.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "Styling/CoreStyle.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraEmitterViewModel.h"
#include "ViewModels/Stack/NiagaraStackRendererItem.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "NiagaraRenderersOwner"

TSharedPtr<FNiagaraEmitterHandleViewModel> FNiagaraStackRenderersOwner::PinEmitterHandleViewModel() const
{
	TSharedPtr<FNiagaraEmitterHandleViewModel> HandleViewModel = EmitterHandleViewModelWeak.Pin();
	if (HandleViewModel.IsValid() && HandleViewModel->IsValid())
	{
		const FNiagaraEmitterHandle* Handle = HandleViewModel->GetEmitterHandle();
		if (Handle != nullptr && (Handle->GetEmitterMode() == ENiagaraEmitterMode::Stateless
			? Handle->GetStatelessEmitter() != nullptr : Handle->GetInstance().GetEmitterData() != nullptr))
		{
			return HandleViewModel;
		}
	}
	return nullptr;
}

bool FNiagaraStackRenderersOwner::IsValid() const
{
	return PinEmitterHandleViewModel().IsValid();
}

UObject* FNiagaraStackRenderersOwner::GetOwnerObject() const
{
	if (TSharedPtr<FNiagaraEmitterHandleViewModel> HandleViewModel = PinEmitterHandleViewModel())
	{
		const FNiagaraEmitterHandle& Handle = *HandleViewModel->GetEmitterHandle();
		return Handle.GetEmitterMode() == ENiagaraEmitterMode::Stateless
			? static_cast<UObject*>(Handle.GetStatelessEmitter()) : Handle.GetInstance().Emitter;
	}
	return nullptr;
}

void FNiagaraStackRenderersOwner::GetRenderers(TArray<UNiagaraRendererProperties*>& OutRenderers) const
{
	if (TSharedPtr<FNiagaraEmitterHandleViewModel> HandleViewModel = PinEmitterHandleViewModel())
	{
		const FNiagaraEmitterHandle& Handle = *HandleViewModel->GetEmitterHandle();
		OutRenderers.Append(Handle.GetEmitterMode() == ENiagaraEmitterMode::Stateless
			? Handle.GetStatelessEmitter()->GetRenderers() : Handle.GetInstance().GetEmitterData()->GetRenderers());
	}
}

void FNiagaraStackRenderersOwner::RemoveRenderer(UNiagaraRendererProperties* Renderer)
{
	if (TSharedPtr<FNiagaraEmitterHandleViewModel> HandleViewModel = PinEmitterHandleViewModel())
	{
		const FNiagaraEmitterHandle& Handle = *HandleViewModel->GetEmitterHandle();
		if (Handle.GetEmitterMode() == ENiagaraEmitterMode::Stateless)
		{
			Handle.GetStatelessEmitter()->RemoveRenderer(Renderer, FGuid());
		}
		else
		{
			const FVersionedNiagaraEmitter Emitter = Handle.GetInstance();
			Emitter.Emitter->RemoveRenderer(Renderer, Emitter.Version);
		}
	}
}

bool FNiagaraStackRenderersOwner::CanMoveRenderer(const UNiagaraRendererProperties* Renderer, int32 NewIndex, bool bIsForDataProcessingOnly) const
{
	if (TSharedPtr<FNiagaraEmitterHandleViewModel> HandleViewModel = PinEmitterHandleViewModel())
	{
		// Processing-only stacks permit inherited reorder for merge processing.
		return UE::Niagara::AssetOperations::CanMoveRenderer(*HandleViewModel->GetEmitterHandle(), Renderer, NewIndex)
			&& (bIsForDataProcessingOnly || !UE::Niagara::AssetOperations::HasBaseRenderer(*HandleViewModel->GetEmitterHandle(), Renderer));
	}
	return false;
}

void FNiagaraStackRenderersOwner::MoveRenderer(UNiagaraRendererProperties* Renderer, int32 NewIndex, bool bIsForDataProcessingOnly)
{
	if (TSharedPtr<FNiagaraEmitterHandleViewModel> HandleViewModel = PinEmitterHandleViewModel())
	{
		if (CanMoveRenderer(Renderer, NewIndex, bIsForDataProcessingOnly))
		{
			// Stack commands own the transaction, including drag-copy positioning.
			UE::Niagara::AssetOperations::MoveRenderer(*HandleViewModel->GetEmitterHandle(), Renderer, NewIndex, false);
		}
	}
}

bool FNiagaraStackRenderersOwner::HasBaseRenderer(UNiagaraRendererProperties* Renderer) const
{
	if (TSharedPtr<FNiagaraEmitterHandleViewModel> HandleViewModel = PinEmitterHandleViewModel())
	{
		return UE::Niagara::AssetOperations::HasBaseRenderer(*HandleViewModel->GetEmitterHandle(), Renderer);
	}
	return false;
}

bool FNiagaraStackRenderersOwner::IsRendererDifferentFromBase(UNiagaraRendererProperties* Renderer) const
{
	if (TSharedPtr<FNiagaraEmitterHandleViewModel> HandleViewModel = PinEmitterHandleViewModel())
	{
		const FNiagaraEmitterHandle& Handle = *HandleViewModel->GetEmitterHandle();
		if (Handle.GetEmitterMode() == ENiagaraEmitterMode::Standard && Renderer != nullptr)
		{
			const FVersionedNiagaraEmitter Emitter = Handle.GetInstance();
			const FVersionedNiagaraEmitter BaseEmitter = Emitter.GetEmitterData()->GetParent();
			return BaseEmitter.Emitter != nullptr &&
				FNiagaraScriptMergeManager::Get()->IsRendererDifferentFromBase(Emitter, BaseEmitter, Renderer->GetMergeId());
		}
	}
	return false;
}

void FNiagaraStackRenderersOwner::ResetRendererToBase(UNiagaraRendererProperties* Renderer) const
{
	if (TSharedPtr<FNiagaraEmitterHandleViewModel> HandleViewModel = PinEmitterHandleViewModel())
	{
		const FNiagaraEmitterHandle& Handle = *HandleViewModel->GetEmitterHandle();
		if (Handle.GetEmitterMode() == ENiagaraEmitterMode::Standard && Renderer != nullptr)
		{
			const FVersionedNiagaraEmitter Emitter = Handle.GetInstance();
			const FVersionedNiagaraEmitter BaseEmitter = Emitter.GetEmitterData()->GetParent();
			FNiagaraScriptMergeManager::Get()->ResetRendererToBase(Emitter, BaseEmitter, Renderer->GetMergeId());
		}
	}
}

TSharedRef<INiagaraStackRenderersOwner> FNiagaraStackRenderersOwnerStandard::CreateShared(
	TSharedRef<FNiagaraEmitterHandleViewModel> EmitterHandleViewModel)
{
	TSharedRef<FNiagaraStackRenderersOwnerStandard> SharedInstance = MakeShared<FNiagaraStackRenderersOwnerStandard>();
	SharedInstance->Initialize(EmitterHandleViewModel);
	return SharedInstance;
}

void FNiagaraStackRenderersOwnerStandard::Initialize(TSharedRef<FNiagaraEmitterHandleViewModel> EmitterHandleViewModel)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(FNiagaraStackRenderersOwnerStandard::Initialize, NiagaraChannel);

	EmitterHandleViewModelWeak = EmitterHandleViewModel;
	DelegateEmitterWeak = EmitterHandleViewModel->GetEmitterHandle()->GetInstance().Emitter;
	if (UNiagaraEmitter* Emitter = DelegateEmitterWeak.Get())
	{
		Emitter->OnRenderersChanged().AddSP(this->AsShared(), &FNiagaraStackRenderersOwnerStandard::EmitterRenderersChanged);
	}
}

FNiagaraStackRenderersOwnerStandard::~FNiagaraStackRenderersOwnerStandard()
{
	TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(FNiagaraStackRenderersOwnerStandard::~FNiagaraStackRenderersOwnerStandard, NiagaraChannel);

	if (DelegateEmitterWeak.IsValid())
	{
		DelegateEmitterWeak->OnRenderersChanged().RemoveAll(this);
	}
}

void FNiagaraStackRenderersOwnerStandard::AddRenderer(UNiagaraRendererProperties* RendererToAdd)
{
	if (TSharedPtr<FNiagaraEmitterHandleViewModel> HandleViewModel = PinEmitterHandleViewModel())
	{
		const FNiagaraEmitterHandle& Handle = *HandleViewModel->GetEmitterHandle();
		if (Handle.GetEmitterMode() != ENiagaraEmitterMode::Standard)
		{
			return;
		}
		const FVersionedNiagaraEmitter Emitter = Handle.GetInstance();
		Emitter.Emitter->AddRenderer(RendererToAdd, Emitter.Version);

		FVersionedNiagaraEmitterData* EmitterData = Emitter.GetEmitterData();
		bool bVarsAdded = false;
		TArray<FNiagaraVariable> MissingAttributes = UNiagaraStackRendererItem::GetMissingVariables(RendererToAdd, EmitterData);
		for (int32 i = 0; i < MissingAttributes.Num(); i++)
		{
			if (UNiagaraStackRendererItem::AddMissingVariable(EmitterData, MissingAttributes[i]))
			{
				bVarsAdded = true;
			}
		}

		FNiagaraSystemUpdateContext SystemUpdate(Emitter, true);

		if (bVarsAdded)
		{
			FNotificationInfo Info(LOCTEXT("AddedVariables", "One or more variables have been added to the Spawn script to support the added renderer."));
			Info.ExpireDuration = 5.0f;
			Info.bFireAndForget = true;
			Info.Image = FCoreStyle::Get().GetBrush(TEXT("MessageLog.Info"));
			FSlateNotificationManager::Get().AddNotification(Info);
		}
	}
}

TSharedRef<INiagaraStackRenderersOwner> FNiagaraStackRenderersOwnerStateless::CreateShared(TSharedRef<FNiagaraEmitterHandleViewModel> EmitterHandleViewModel)
{
	TSharedRef<FNiagaraStackRenderersOwnerStateless> SharedInstance = MakeShared<FNiagaraStackRenderersOwnerStateless>();
	SharedInstance->Initialize(EmitterHandleViewModel);
	return SharedInstance;
}

void FNiagaraStackRenderersOwnerStateless::Initialize(TSharedRef<FNiagaraEmitterHandleViewModel> EmitterHandleViewModel)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(FNiagaraStackRenderersOwnerStateless::Initialize, NiagaraChannel);

	EmitterHandleViewModelWeak = EmitterHandleViewModel;
	DelegateEmitterWeak = EmitterHandleViewModel->GetEmitterHandle()->GetStatelessEmitter();
	if (DelegateEmitterWeak.IsValid())
	{
		DelegateEmitterWeak->OnRenderersChanged().AddSP(this->AsShared(), &FNiagaraStackRenderersOwnerStateless::EmitterRenderersChanged);
	}
}

FNiagaraStackRenderersOwnerStateless::~FNiagaraStackRenderersOwnerStateless()
{
	TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(FNiagaraStackRenderersOwnerStateless::~FNiagaraStackRenderersOwnerStateless, NiagaraChannel);

	if (DelegateEmitterWeak.IsValid())
	{
		DelegateEmitterWeak->OnRenderersChanged().RemoveAll(this);
	}
}

bool FNiagaraStackRenderersOwnerStateless::SupportsRendererClass(const UClass* RendererClass) const
{
	static const FName NAME_SupportsStateless("SupportsStateless");
	return RendererClass->HasMetaData(NAME_SupportsStateless);
}

void FNiagaraStackRenderersOwnerStateless::AddRenderer(UNiagaraRendererProperties* RendererToAdd)
{
	if (TSharedPtr<FNiagaraEmitterHandleViewModel> HandleViewModel = PinEmitterHandleViewModel())
	{
		const FNiagaraEmitterHandle& Handle = *HandleViewModel->GetEmitterHandle();
		if (Handle.GetEmitterMode() == ENiagaraEmitterMode::Stateless)
		{
			Handle.GetStatelessEmitter()->AddRenderer(RendererToAdd, FGuid());
		}
	}
}

const FSlateBrush* FNiagaraStackRenderersOwnerStateless::GetIconBrush() const
{
	return FNiagaraEditorStyle::Get().GetBrush("NiagaraEditor.Stateless.RenderIcon");
}

#undef LOCTEXT_NAMESPACE
