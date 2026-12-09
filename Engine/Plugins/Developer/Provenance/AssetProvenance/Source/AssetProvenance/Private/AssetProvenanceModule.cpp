// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetProvenanceModule.h"

#include "LogAssetProvenance.h"
#include "Provenance/Data/ProvenanceStandardRef.h"
#include "Provenance/Proxy/ProxyProvenanceStandard.h"
#include "Provenance/Utils/GenerativeAIAssetTagUtils.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/Object.h"

namespace UE::AssetProvenance
{
FAssetProvenanceModule& FAssetProvenanceModule::GetChecked()
{
	// LoadModuleChecked is game thread only.
	if (IsInGameThread())
	{
		return static_cast<FAssetProvenanceModule&>(IAssetProvenanceModule::Get());
	}
	return FModuleManager::GetModuleChecked<FAssetProvenanceModule>(TEXT("AssetProvenance"));
}

void FAssetProvenanceModule::StartupModule()
{
	SettingsSynchronizer = MakeUnique<FProvenanceSettingsSynchronizer>();
	ProvenanceAccess = MakeUnique<FUnrealAssetProvenanceManager>(SigningSetupWorkflow);
	GenerativeAIAssetTagHandle = UObject::FAssetRegistryTag::OnGetExtraObjectTagsWithContext.AddStatic(&GenerativeAIAssetTagUtils::AddAssetRegistryTag);
}

void FAssetProvenanceModule::ShutdownModule()
{
	UObject::FAssetRegistryTag::OnGetExtraObjectTagsWithContext.Remove(GenerativeAIAssetTagHandle);
	GenerativeAIAssetTagHandle.Reset();
	ProvenanceAccess.Reset();
	SettingsSynchronizer.Reset();
}

void FAssetProvenanceModule::RegisterProvenanceStandard(FName InIdentifier, const FProvenanceStandardRegistration& InRegistration)
{
	// Held until the signing setup is registered: PrepareSigning passes for a standard without one, so a worker must not find the standard first.
	const UE::TWriteScopeLock WriteLock(RegisteredStandardsLock);
	const bool bAlreadyContained = RegisteredStandards.ContainsByPredicate([InIdentifier](const FProvenanceStandardRef& Info)
	{
		return Info.Identifier == InIdentifier;
	});
	if (!ensureMsgf(!bAlreadyContained, TEXT("A provenance standard is already registered as '%s'."), *InIdentifier.ToString()))
	{
		return;
	}

	const TSharedRef<IProvenanceStandard> Proxy = MakeShared<FProxyProvenanceStandard>(InRegistration.Standard, InIdentifier, SigningSetupWorkflow);
	RegisteredStandards.Emplace(InIdentifier, Proxy);

	if (InRegistration.SigningSetup)
	{
		SigningSetupWorkflow->RegisterStandardSetup(InIdentifier, InRegistration.SigningSetup.ToSharedRef());
	}
}

void FAssetProvenanceModule::UnregisterProvenanceStandard(FName InIdentifier)
{
	// Held while the signing setup is removed, so a worker never finds the standard without it.
	const UE::TWriteScopeLock WriteLock(RegisteredStandardsLock);
	SigningSetupWorkflow->UnregisterStandardSetup(InIdentifier);

	const int32 Index = RegisteredStandards.IndexOfByPredicate([InIdentifier](const FProvenanceStandardRef& Info)
	{
		return Info.Identifier == InIdentifier;
	});
	if (ensure(RegisteredStandards.IsValidIndex(Index)))
	{
		RegisteredStandards.RemoveAt(Index);
	}
}

TArray<FProvenanceStandardRef> FAssetProvenanceModule::GetStandards() const
{
	const UE::TReadScopeLock ReadLock(RegisteredStandardsLock);
	return RegisteredStandards;
}

TOptional<FProvenanceStandardRef> FAssetProvenanceModule::GetDefaultStandard() const
{
	const UE::TReadScopeLock ReadLock(RegisteredStandardsLock);
	if (RegisteredStandards.IsEmpty())
	{
		UE_LOGF(LogAssetProvenance, Warning, "No provenance standard is registered, so there is nothing to record an asset's history with.");
		return {};
	}

	// TODO DP: The first registered one is only defensible while there is one. Make this a setting once a second
	// standard exists and the choice starts to mean something.
	return RegisteredStandards[0];
}

IMPLEMENT_MODULE(FAssetProvenanceModule, AssetProvenance)
}

