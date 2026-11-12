// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditApi/NiagaraEditApiRenderers.h"

#include "AssetOperations/NiagaraRendererAssetOperations.h"
#include "EditApi/NiagaraEditApiUtilities.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditApiRenderers)

namespace NiagaraEditApiRenderersPrivate
{
	using UE::Niagara::EditApi::FormatId;
	using UE::Niagara::EditApi::RaiseError;

	/** The handle, or null with OutError set. */
	const FNiagaraEmitterHandle* FindEmitterHandle(const UNiagaraSystem* System, const FGuid& EmitterHandleId, FString& OutError)
	{
		if (System == nullptr)
		{
			OutError = TEXT("System is null.");
			return nullptr;
		}
		const FNiagaraEmitterHandle* Handle = System->GetEmitterHandles().FindByPredicate([&EmitterHandleId](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetId() == EmitterHandleId; });
		if (Handle == nullptr)
		{
			OutError = FString::Printf(TEXT("'%s' has no emitter handle %s."), *System->GetPathName(), *FormatId(EmitterHandleId));
		}
		return Handle;
	}

	FString DescribeRenderer(const UNiagaraRendererProperties& Renderer)
	{
		return FString::Printf(TEXT("'%s' (%s)"), *Renderer.GetName(), *Renderer.GetClass()->GetDisplayNameText().ToString());
	}

	FString DescribeRendererCount(int32 NumRenderers)
	{
		return FString::Printf(TEXT("%d %s"), NumRenderers, NumRenderers == 1 ? TEXT("renderer") : TEXT("renderers"));
	}

	/** The handle whose renderer list holds the renderer, or null with OutError set once it has been removed or when it is outside a system. */
	const FNiagaraEmitterHandle* FindOwningHandle(const UNiagaraRendererProperties& Renderer, FString& OutError)
	{
		const UNiagaraSystem* System = Renderer.GetTypedOuter<UNiagaraSystem>();
		if (System == nullptr)
		{
			OutError = FString::Printf(TEXT("Renderer %s belongs to an emitter asset, not a system; the renderers area edits the renderers of a system's emitters."), *DescribeRenderer(Renderer));
			return nullptr;
		}
		for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
		{
			if (UE::Niagara::AssetOperations::GetRenderers(Handle).Contains(&Renderer))
			{
				return &Handle;
			}
		}
		OutError = FString::Printf(TEXT("Renderer %s is no longer one of its emitter's renderers."), *DescribeRenderer(Renderer));
		return nullptr;
	}

	FString DescribeAddableClasses(const FNiagaraEmitterHandle& Handle)
	{
		TArray<FString> ClassNames;
		for (const UClass* RendererClass : UE::Niagara::AssetOperations::GetAddableRendererClasses(Handle))
		{
			ClassNames.Add(RendererClass->GetName());
		}
		return FString::Join(ClassNames, TEXT(", "));
	}
}

TArray<UNiagaraRendererProperties*> UNiagaraEditApiRenderers::GetRenderers(const UNiagaraSystem* System, FGuid EmitterHandleId) const
{
	using namespace NiagaraEditApiRenderersPrivate;
	FString Error;
	const FNiagaraEmitterHandle* Handle = FindEmitterHandle(System, EmitterHandleId, Error);
	if (!Handle)
	{
		return RaiseError<TArray<UNiagaraRendererProperties*>>(Error);
	}
	return TArray<UNiagaraRendererProperties*>(UE::Niagara::AssetOperations::GetRenderers(*Handle));
}

TArray<TSubclassOf<UNiagaraRendererProperties>> UNiagaraEditApiRenderers::GetRendererClasses(const UNiagaraSystem* System, FGuid EmitterHandleId) const
{
	using namespace NiagaraEditApiRenderersPrivate;
	FString Error;
	const FNiagaraEmitterHandle* Handle = FindEmitterHandle(System, EmitterHandleId, Error);
	if (!Handle)
	{
		return RaiseError<TArray<TSubclassOf<UNiagaraRendererProperties>>>(Error);
	}
	TArray<TSubclassOf<UNiagaraRendererProperties>> RendererClasses;
	for (UClass* RendererClass : UE::Niagara::AssetOperations::GetAddableRendererClasses(*Handle))
	{
		RendererClasses.Add(RendererClass);
	}
	return RendererClasses;
}

UNiagaraRendererProperties* UNiagaraEditApiRenderers::AddRenderer(UNiagaraSystem* System, FGuid EmitterHandleId, TSubclassOf<UNiagaraRendererProperties> RendererClass, int32 Index, bool bShouldTransact)
{
	using namespace NiagaraEditApiRenderersPrivate;
	FString Error;
	const FNiagaraEmitterHandle* Handle = FindEmitterHandle(System, EmitterHandleId, Error);
	if (!Handle)
	{
		return RaiseError<UNiagaraRendererProperties*>(Error);
	}
	if (!UE::Niagara::AssetOperations::GetAddableRendererClasses(*Handle).Contains(RendererClass.Get()))
	{
		return RaiseError<UNiagaraRendererProperties*>(FString::Printf(TEXT("'%s' is not a renderer emitter '%s' can add; use one of: %s."), *GetNameSafe(RendererClass.Get()), *Handle->GetName().ToString(), *DescribeAddableClasses(*Handle)));
	}
	const int32 NumRenderers = UE::Niagara::AssetOperations::GetRenderers(*Handle).Num();
	if (Index != INDEX_NONE && (Index < 0 || Index > NumRenderers))
	{
		return RaiseError<UNiagaraRendererProperties*>(FString::Printf(TEXT("Index %d is out of range; emitter '%s' has %s, so use 0 to %d, or -1 to append."), Index, *Handle->GetName().ToString(), *DescribeRendererCount(NumRenderers), NumRenderers));
	}
	UNiagaraRendererProperties* Renderer = UE::Niagara::AssetOperations::AddRenderer(*Handle, RendererClass, Index, bShouldTransact);
	if (!Renderer)
	{
		return RaiseError<UNiagaraRendererProperties*>(FString::Printf(TEXT("Could not add a renderer to emitter '%s'; it has no emitter data."), *Handle->GetName().ToString()));
	}
	return Renderer;
}

void UNiagaraEditApiRenderers::RemoveRenderer(UNiagaraRendererProperties* Renderer, bool bShouldTransact)
{
	using namespace NiagaraEditApiRenderersPrivate;
	if (!Renderer)
	{
		RaiseError<void>(TEXT("Renderer is null."));
		return;
	}
	FString Error;
	const FNiagaraEmitterHandle* Handle = FindOwningHandle(*Renderer, Error);
	if (!Handle)
	{
		RaiseError<void>(Error);
		return;
	}
	if (UE::Niagara::AssetOperations::HasBaseRenderer(*Handle, Renderer))
	{
		RaiseError<void>(FString::Printf(TEXT("Renderer %s is inherited from the parent emitter and can only be removed there."), *DescribeRenderer(*Renderer)));
		return;
	}
	UE::Niagara::AssetOperations::RemoveRenderer(*Handle, Renderer, bShouldTransact);
}

void UNiagaraEditApiRenderers::MoveRenderer(UNiagaraRendererProperties* Renderer, int32 Index, bool bShouldTransact)
{
	using namespace NiagaraEditApiRenderersPrivate;
	if (!Renderer)
	{
		RaiseError<void>(TEXT("Renderer is null."));
		return;
	}
	FString Error;
	const FNiagaraEmitterHandle* Handle = FindOwningHandle(*Renderer, Error);
	if (!Handle)
	{
		RaiseError<void>(Error);
		return;
	}
	const TConstArrayView<UNiagaraRendererProperties*> Renderers = UE::Niagara::AssetOperations::GetRenderers(*Handle);
	if (Index < 0 || Index >= Renderers.Num())
	{
		RaiseError<void>(FString::Printf(TEXT("Index %d is out of range; emitter '%s' has %s, so use 0 to %d."), Index, *Handle->GetName().ToString(), *DescribeRendererCount(Renderers.Num()), Renderers.Num() - 1));
		return;
	}
	if (Renderers.IndexOfByKey(Renderer) == Index)
	{
		return;
	}
	if (UE::Niagara::AssetOperations::HasBaseRenderer(*Handle, Renderer))
	{
		RaiseError<void>(FString::Printf(TEXT("Renderer %s is inherited from the parent emitter and can only be moved there."), *DescribeRenderer(*Renderer)));
		return;
	}
	UE::Niagara::AssetOperations::MoveRenderer(*Handle, Renderer, Index, bShouldTransact);
}

UNiagaraRendererProperties* UNiagaraEditApiRenderers::ResetRendererToBase(UNiagaraRendererProperties* Renderer, bool bShouldTransact)
{
	using namespace NiagaraEditApiRenderersPrivate;
	if (!Renderer)
	{
		return RaiseError<UNiagaraRendererProperties*>(TEXT("Renderer is null."));
	}
	FString Error;
	const FNiagaraEmitterHandle* Handle = FindOwningHandle(*Renderer, Error);
	if (!Handle)
	{
		return RaiseError<UNiagaraRendererProperties*>(Error);
	}
	if (!UE::Niagara::AssetOperations::HasBaseRenderer(*Handle, Renderer))
	{
		return RaiseError<UNiagaraRendererProperties*>(FString::Printf(TEXT("Renderer %s was not inherited from a parent emitter, so it has nothing to reset to."), *DescribeRenderer(*Renderer)));
	}
	if (!UE::Niagara::AssetOperations::CanResetRendererToBase(*Handle, Renderer))
	{
		return RaiseError<UNiagaraRendererProperties*>(FString::Printf(TEXT("Renderer %s already matches the parent emitter's."), *DescribeRenderer(*Renderer)));
	}
	UNiagaraRendererProperties* Replacement = UE::Niagara::AssetOperations::ResetRendererToBase(*Handle, Renderer, bShouldTransact);
	if (!Replacement)
	{
		return RaiseError<UNiagaraRendererProperties*>(FString::Printf(TEXT("Could not reset renderer %s to the parent emitter's."), *DescribeRenderer(*Renderer)));
	}
	return Replacement;
}
