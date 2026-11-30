// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditApi/NiagaraEditApiSystems.h"

#include "AssetOperations/NiagaraSystemAssetOperations.h"
#include "EditApi/NiagaraEditApiUtilities.h"
#include "NiagaraCommon.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterFactoryNew.h"
#include "NiagaraScript.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemEditorData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditApiSystems)

TArray<FNiagaraEmitterHandle> UNiagaraEditApiSystems::GetEmitterHandles(UNiagaraSystem* System) const
{
	if (System == nullptr)
	{
		return UE::Niagara::EditApi::RaiseError<TArray<FNiagaraEmitterHandle>>(TEXT("No Niagara system was given."));
	}
	return System->GetEmitterHandles();
}

UNiagaraScript* UNiagaraEditApiSystems::GetSystemSpawnScript(UNiagaraSystem* System) const
{
	if (System == nullptr)
	{
		return UE::Niagara::EditApi::RaiseError<UNiagaraScript*>(TEXT("No Niagara system was given."));
	}
	return System->GetSystemSpawnScript();
}

UNiagaraScript* UNiagaraEditApiSystems::GetSystemUpdateScript(UNiagaraSystem* System) const
{
	if (System == nullptr)
	{
		return UE::Niagara::EditApi::RaiseError<UNiagaraScript*>(TEXT("No Niagara system was given."));
	}
	return System->GetSystemUpdateScript();
}

namespace NiagaraEditApiSystemsPrivate
{
	const FNiagaraEmitterHandle* ResolveHandle(UNiagaraSystem* System, FGuid EmitterId)
	{
		if (!System)
		{
			return UE::Niagara::EditApi::RaiseError<const FNiagaraEmitterHandle*>(TEXT("No Niagara system was given."));
		}
		if (EmitterId.IsValid())
		{
			if (const FNiagaraEmitterHandle* Handle = System->GetEmitterHandles().FindByPredicate([EmitterId](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetId() == EmitterId; }))
			{
				return Handle;
			}
		}
		return UE::Niagara::EditApi::RaiseError<const FNiagaraEmitterHandle*>(FString::Printf(TEXT("System '%s' has no emitter with ID %s. Use get_emitter_handles to inspect its emitters."), *System->GetPathName(), *UE::Niagara::EditApi::FormatId(EmitterId)));
	}

	bool CanChangeMembership(UNiagaraSystem* System)
	{
		const UNiagaraSystemEditorData* Data = System ? Cast<UNiagaraSystemEditorData>(System->GetEditorData()) : nullptr;
		if (!Data || Data->GetOwningSystemIsPlaceholder() || !UE::Niagara::AssetOperations::CanAddEmitters(*System))
		{
			return UE::Niagara::EditApi::RaiseError<bool>(TEXT("An initialized Niagara system asset is required."));
		}
		return true;
	}

	FNiagaraEmitterHandle AddInstance(UNiagaraSystem& System, UNiagaraEmitter& Source, FGuid Version, bool bShouldTransact)
	{
		const FGuid Id = UE::Niagara::AssetOperations::AddEmitter(System, Source, Version, true, bShouldTransact);
		if (Id.IsValid())
		{
			// TODO(UE-418201): Remove the compile request from this edit.
			System.RequestCompile(false);
		}
		const FNiagaraEmitterHandle* Added = System.GetEmitterHandles().FindByPredicate([Id](const FNiagaraEmitterHandle& Handle) { return Handle.GetId() == Id; });
		return Added ? *Added : UE::Niagara::EditApi::RaiseError<FNiagaraEmitterHandle>(TEXT("The new emitter handle was not registered on the system."));
	}
}

FNiagaraEmitterHandle UNiagaraEditApiSystems::GetEmitterHandle(UNiagaraSystem* System, FGuid EmitterId) const
{
	const FNiagaraEmitterHandle* Stored = NiagaraEditApiSystemsPrivate::ResolveHandle(System, EmitterId);
	return Stored ? *Stored : FNiagaraEmitterHandle();
}

FNiagaraEmitterHandle UNiagaraEditApiSystems::AddEmitter(UNiagaraSystem* System, UNiagaraEmitter* Source, FGuid EmitterVersion, bool bShouldTransact)
{
	if (!NiagaraEditApiSystemsPrivate::CanChangeMembership(System))
	{
		return {};
	}
	if (!Source || !Source->IsAsset())
	{
		return UE::Niagara::EditApi::RaiseError<FNiagaraEmitterHandle>(TEXT("Source must be a Niagara emitter asset."));
	}
	const FVersionedNiagaraEmitterData* Data = Source->GetEmitterData(EmitterVersion);
	if (!Data || (EmitterVersion.IsValid() && Data->Version.VersionGuid != EmitterVersion))
	{
		return UE::Niagara::EditApi::RaiseError<FNiagaraEmitterHandle>(FString::Printf(TEXT("Emitter '%s' has no version %s."), *Source->GetPathName(), *EmitterVersion.ToString()));
	}
	// Creating the child duplicates the graph and appends the source scratch scripts to its parent container.
	if (!Data->GraphSource || !Data->ParentScratchPads)
	{
		return UE::Niagara::EditApi::RaiseError<FNiagaraEmitterHandle>(FString::Printf(TEXT("Emitter '%s' has no initialized authoring graph or parent scratch-pad container."), *Source->GetPathName()));
	}
	return NiagaraEditApiSystemsPrivate::AddInstance(*System, *Source, Data->Version.VersionGuid, bShouldTransact);
}

FNiagaraEmitterHandle UNiagaraEditApiSystems::AddEmptyEmitter(UNiagaraSystem* System, bool bShouldTransact)
{
	if (!NiagaraEditApiSystemsPrivate::CanChangeMembership(System))
	{
		return {};
	}
	UNiagaraEmitter* Empty = UNiagaraEmitterFactoryNew::CreateEmptyEmitter();
	return NiagaraEditApiSystemsPrivate::AddInstance(*System, *Empty, Empty->GetExposedVersion().VersionGuid, bShouldTransact);
}

void UNiagaraEditApiSystems::RenameEmitter(UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle, const FString& Name, bool bShouldTransact)
{
	const FNiagaraEmitterHandle* Stored = NiagaraEditApiSystemsPrivate::ResolveHandle(System, EmitterHandle.GetId());
	if (!Stored)
	{
		return;
	}
	FText Error;
	if (!UE::Niagara::AssetOperations::ValidateEmitterName(Name, Error))
	{
		return UE::Niagara::EditApi::RaiseError<void>(Error.ToString());
	}
	if (!Name.Equals(FNiagaraUtilities::SanitizeNameForObjectsAndPackages(Name), ESearchCase::CaseSensitive))
	{
		return UE::Niagara::EditApi::RaiseError<void>(FString::Printf(TEXT("'%s' contains invalid emitter name characters."), *Name));
	}
	const FName RequestedName(*Name);
	if (Stored->GetName().IsEqual(RequestedName, ENameCase::CaseSensitive, false))
	{
		if (Stored->GetName() != RequestedName)
		{
			return UE::Niagara::EditApi::RaiseError<void>(TEXT("Niagara cannot rename an emitter by changing only its numeric FName suffix."));
		}
		return;
	}
	for (const FNiagaraEmitterHandle& Other : System->GetEmitterHandles())
	{
		// Niagara generates unique names using the plain text portion, including for numbered FNames.
		if (Other.GetId() != Stored->GetId() && FName(Other.GetName(), 0) == FName(RequestedName, 0))
		{
			return UE::Niagara::EditApi::RaiseError<void>(FString::Printf(TEXT("Emitter name '%s' is already in use in '%s'."), *Name, *System->GetPathName()));
		}
	}
	if (UE::Niagara::AssetOperations::RenameEmitter(*System, Stored->GetId(), RequestedName, bShouldTransact))
	{
		// TODO(UE-418201): Remove the compile request from this edit.
		System->RequestCompile(false);
	}
}

void UNiagaraEditApiSystems::SetEmitterEnabled(UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle, bool bEnabled, bool bShouldTransact)
{
	if (const FNiagaraEmitterHandle* Stored = NiagaraEditApiSystemsPrivate::ResolveHandle(System, EmitterHandle.GetId()))
	{
		// TODO(UE-418201): Remove the compile request from this edit.
		UE::Niagara::AssetOperations::SetEmitterEnabled(*System, Stored->GetId(), bEnabled, /*bRequestRecompile=*/true, bShouldTransact);
	}
}

void UNiagaraEditApiSystems::RemoveEmitter(UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle, bool bShouldTransact)
{
	const FNiagaraEmitterHandle* Stored = NiagaraEditApiSystemsPrivate::ResolveHandle(System, EmitterHandle.GetId());
	if (Stored && NiagaraEditApiSystemsPrivate::CanChangeMembership(System))
	{
		const TSet<FGuid> Ids = {Stored->GetId()};
		UE::Niagara::AssetOperations::DeleteEmitters(*System, Ids, bShouldTransact);
		// TODO(UE-418201): Remove the compile request from this edit.
		System->RequestCompile(false);
	}
}
