// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditApi/NiagaraEditApiRenderers.h"

#include "AssetOperations/NiagaraRendererAssetOperations.h"
#include "AssetOperations/NiagaraRendererMaterialParameterAssetOperations.h"
#include "EditApi/NiagaraEditApiUtilities.h"
#include "Materials/MaterialParameters.h"
#include "NiagaraEditorSettings.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraRendererMaterialParameters.h"
#include "NiagaraSystem.h"
#include "ParameterBindings/NiagaraParameterBindingResolver.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditApiRenderers)

namespace NiagaraEditApiRenderersPrivate
{
	using UE::Niagara::EditApi::FormatId;
	using UE::Niagara::EditApi::RaiseError;

	/** The handle, or null with OutError set. */
	const FNiagaraEmitterHandle* FindEmitterHandle(const UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle, FString& OutError)
	{
		if (System == nullptr)
		{
			OutError = TEXT("System is null.");
			return nullptr;
		}
		return UE::Niagara::EditApi::FindEmitterHandle(*System, EmitterHandle, OutError);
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

	/** Empty when Index is a valid insert position, -1 appending. */
	FString ValidateInsertIndex(const FNiagaraEmitterHandle& Handle, int32 Index)
	{
		const int32 NumRenderers = UE::Niagara::AssetOperations::GetRenderers(Handle).Num();
		if (Index != INDEX_NONE && (Index < 0 || Index > NumRenderers))
		{
			return FString::Printf(TEXT("Index %d is out of range; emitter '%s' has %s, so use 0 to %d, or -1 to append."), Index, *Handle.GetName().ToString(), *DescribeRendererCount(NumRenderers), NumRenderers);
		}
		return FString();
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

	/** The renderer's material parameters, or null after raising. */
	FNiagaraRendererMaterialParameters* FindMaterialParameters(UNiagaraRendererProperties* Renderer)
	{
		if (Renderer == nullptr)
		{
			return RaiseError<FNiagaraRendererMaterialParameters*>(TEXT("Renderer is null."));
		}
		FNiagaraRendererMaterialParameters* MaterialParameters = UE::Niagara::AssetOperations::FindRendererMaterialParameters(*Renderer);
		if (MaterialParameters == nullptr)
		{
			return RaiseError<FNiagaraRendererMaterialParameters*>(FString::Printf(TEXT("Renderer %s has no material parameters."), *DescribeRenderer(*Renderer)));
		}
		return MaterialParameters;
	}

	FNiagaraParameterBindingHandle MakeEntryHandle(UNiagaraRendererProperties& Renderer, int32 EntryIndex)
	{
		const FNiagaraRendererMaterialParameters* MaterialParameters = UE::Niagara::AssetOperations::FindRendererMaterialParameters(Renderer);
		UE::Niagara::ParameterBindings::FParameterBindingLocation Location;
		if (MaterialParameters != nullptr && MaterialParameters->Parameters.IsValidIndex(EntryIndex) && UE::Niagara::ParameterBindings::FindParameterBindingLocation(Renderer, MaterialParameters->Parameters[EntryIndex], Location))
		{
			return FNiagaraParameterBindingHandle(Location.Owner, Location.Path);
		}
		return FNiagaraParameterBindingHandle();
	}

	FString JoinNames(TConstArrayView<FName> Names)
	{
		return Names.Num() > 0 ? FString::JoinBy(Names, TEXT(", "), [](FName Name) { return Name.ToString(); }) : FString(TEXT("none"));
	}
}

TArray<UNiagaraRendererProperties*> UNiagaraEditApiRenderers::GetRenderers(const UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle) const
{
	using namespace NiagaraEditApiRenderersPrivate;
	FString Error;
	const FNiagaraEmitterHandle* Handle = FindEmitterHandle(System, EmitterHandle, Error);
	if (!Handle)
	{
		return RaiseError<TArray<UNiagaraRendererProperties*>>(Error);
	}
	return TArray<UNiagaraRendererProperties*>(UE::Niagara::AssetOperations::GetRenderers(*Handle));
}

TArray<TSubclassOf<UNiagaraRendererProperties>> UNiagaraEditApiRenderers::GetRendererClasses(const UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle) const
{
	using namespace NiagaraEditApiRenderersPrivate;
	FString Error;
	const FNiagaraEmitterHandle* Handle = FindEmitterHandle(System, EmitterHandle, Error);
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

UNiagaraRendererProperties* UNiagaraEditApiRenderers::AddRenderer(UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle, TSubclassOf<UNiagaraRendererProperties> RendererClass, int32 Index, bool bShouldTransact)
{
	using namespace NiagaraEditApiRenderersPrivate;
	FString Error;
	const FNiagaraEmitterHandle* Handle = FindEmitterHandle(System, EmitterHandle, Error);
	if (!Handle)
	{
		return RaiseError<UNiagaraRendererProperties*>(Error);
	}
	if (!UE::Niagara::AssetOperations::GetAddableRendererClasses(*Handle).Contains(RendererClass.Get()))
	{
		return RaiseError<UNiagaraRendererProperties*>(FString::Printf(TEXT("'%s' is not a renderer emitter '%s' can add; use one of: %s."), *GetNameSafe(RendererClass.Get()), *Handle->GetName().ToString(), *DescribeAddableClasses(*Handle)));
	}
	Error = ValidateInsertIndex(*Handle, Index);
	if (!Error.IsEmpty())
	{
		return RaiseError<UNiagaraRendererProperties*>(Error);
	}
	UNiagaraRendererProperties* Renderer = UE::Niagara::AssetOperations::AddRenderer(*Handle, RendererClass, Index, bShouldTransact);
	if (!Renderer)
	{
		return RaiseError<UNiagaraRendererProperties*>(FString::Printf(TEXT("Could not add a renderer to emitter '%s'; it has no emitter data."), *Handle->GetName().ToString()));
	}
	return Renderer;
}

UNiagaraRendererProperties* UNiagaraEditApiRenderers::CopyRenderer(UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle, const UNiagaraRendererProperties* Source, int32 Index, bool bShouldTransact)
{
	using namespace NiagaraEditApiRenderersPrivate;
	FString Error;
	const FNiagaraEmitterHandle* Handle = FindEmitterHandle(System, EmitterHandle, Error);
	if (!Handle)
	{
		return RaiseError<UNiagaraRendererProperties*>(Error);
	}
	if (!Source)
	{
		return RaiseError<UNiagaraRendererProperties*>(TEXT("Source renderer is null."));
	}
	if (!UE::Niagara::AssetOperations::IsRendererClassSupported(*Handle, Source->GetClass()) || !GetDefault<UNiagaraEditorSettings>()->IsVisibleClass(Source->GetClass()))
	{
		return RaiseError<UNiagaraRendererProperties*>(FString::Printf(TEXT("Renderer %s cannot be copied to emitter '%s'; its class is not one it can add. Use one of: %s."), *DescribeRenderer(*Source), *Handle->GetName().ToString(), *DescribeAddableClasses(*Handle)));
	}
	Error = ValidateInsertIndex(*Handle, Index);
	if (!Error.IsEmpty())
	{
		return RaiseError<UNiagaraRendererProperties*>(Error);
	}
	UNiagaraRendererProperties* Renderer = UE::Niagara::AssetOperations::AddRendererCopy(*Handle, *Source, Index, bShouldTransact);
	if (!Renderer)
	{
		return RaiseError<UNiagaraRendererProperties*>(FString::Printf(TEXT("Could not copy renderer %s to emitter '%s'; it has no emitter data."), *DescribeRenderer(*Source), *Handle->GetName().ToString()));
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

TArray<FNiagaraApiMaterialParameterDescriptor> UNiagaraEditApiRenderers::GetMaterialParameters(UNiagaraRendererProperties* Renderer) const
{
	using namespace NiagaraEditApiRenderersPrivate;

	TArray<FNiagaraApiMaterialParameterDescriptor> Descriptors;
	const FNiagaraRendererMaterialParameters* MaterialParameters = FindMaterialParameters(Renderer);
	if (MaterialParameters == nullptr)
	{
		return Descriptors;
	}

	for (const UE::Niagara::AssetOperations::FRendererMaterialParameterInfo& Info : UE::Niagara::AssetOperations::GatherRendererMaterialParameters(*Renderer))
	{
		FNiagaraApiMaterialParameterDescriptor& Descriptor = Descriptors.AddDefaulted_GetRef();
		Descriptor.Name = Info.Name;
		Descriptor.ParameterType = StaticEnum<EMaterialParameterType>()->GetNameStringByValue(int64(Info.Type));
		Descriptor.Description = Info.Description;
		const int32 EntryIndex = UE::Niagara::AssetOperations::FindRendererMaterialParameterEntry(*MaterialParameters, Info.Name);
		Descriptor.bAdded = EntryIndex != INDEX_NONE;
		if (Descriptor.bAdded)
		{
			Descriptor.Handle = MakeEntryHandle(*Renderer, EntryIndex);
		}
	}
	return Descriptors;
}

FNiagaraParameterBindingHandle UNiagaraEditApiRenderers::AddMaterialParameter(UNiagaraRendererProperties* Renderer, FName MaterialParameterName, bool bShouldTransact)
{
	using namespace NiagaraEditApiRenderersPrivate;

	if (FindMaterialParameters(Renderer) == nullptr)
	{
		return FNiagaraParameterBindingHandle();
	}

	TArray<FName> Available;
	for (const UE::Niagara::AssetOperations::FRendererMaterialParameterInfo& Info : UE::Niagara::AssetOperations::GatherRendererMaterialParameters(*Renderer))
	{
		Available.AddUnique(Info.Name);
	}
	if (!Available.Contains(MaterialParameterName))
	{
		return RaiseError<FNiagaraParameterBindingHandle>(FString::Printf(TEXT("'%s' is not a parameter the materials of renderer %s expose to it. Available: %s."), *MaterialParameterName.ToString(), *DescribeRenderer(*Renderer), *JoinNames(Available)));
	}

	const int32 EntryIndex = UE::Niagara::AssetOperations::AddRendererMaterialParameter(*Renderer, MaterialParameterName, bShouldTransact);
	const FNiagaraParameterBindingHandle Handle = MakeEntryHandle(*Renderer, EntryIndex);
	if (Handle.Owner == nullptr)
	{
		return RaiseError<FNiagaraParameterBindingHandle>(FString::Printf(TEXT("Could not add '%s' to renderer %s; it is not editable in its current state."), *MaterialParameterName.ToString(), *DescribeRenderer(*Renderer)));
	}
	return Handle;
}

void UNiagaraEditApiRenderers::RemoveMaterialParameter(UNiagaraRendererProperties* Renderer, FName MaterialParameterName, bool bShouldTransact)
{
	using namespace NiagaraEditApiRenderersPrivate;

	const FNiagaraRendererMaterialParameters* MaterialParameters = FindMaterialParameters(Renderer);
	if (MaterialParameters == nullptr)
	{
		return;
	}

	if (UE::Niagara::AssetOperations::FindRendererMaterialParameterEntry(*MaterialParameters, MaterialParameterName) == INDEX_NONE)
	{
		TArray<FName> Added;
		for (const FNiagaraRendererMaterialParameter& Parameter : MaterialParameters->Parameters)
		{
			Added.AddUnique(Parameter.MaterialParameterName);
		}
		RaiseError<void>(FString::Printf(TEXT("Renderer %s has no entry for '%s'. Its entries are: %s."), *DescribeRenderer(*Renderer), *MaterialParameterName.ToString(), *JoinNames(Added)));
		return;
	}

	if (!UE::Niagara::AssetOperations::RemoveRendererMaterialParameter(*Renderer, MaterialParameterName, bShouldTransact))
	{
		RaiseError<void>(FString::Printf(TEXT("Could not remove '%s' from renderer %s; it is not editable in its current state."), *MaterialParameterName.ToString(), *DescribeRenderer(*Renderer)));
	}
}
