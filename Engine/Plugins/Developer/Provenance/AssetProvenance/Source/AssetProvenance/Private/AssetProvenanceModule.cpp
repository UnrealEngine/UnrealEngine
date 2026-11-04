// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetProvenanceModule.h"

#include "LogAssetProvenance.h"
#include "Provenance/Data/ProvenanceStandardRef.h"
#include "Provenance/Utils/GenerativeAIAssetTagUtils.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/Object.h"

namespace UE::AssetProvenance
{
void FAssetProvenanceModule::StartupModule()
{
	ProvenanceAccess = MakeUnique<FUnrealAssetProvenanceManager>();
	GenerativeAIAssetTagHandle = UObject::FAssetRegistryTag::OnGetExtraObjectTagsWithContext.AddStatic(&GenerativeAIAssetTagUtils::AddAssetRegistryTag);
}

void FAssetProvenanceModule::ShutdownModule()
{
	UObject::FAssetRegistryTag::OnGetExtraObjectTagsWithContext.Remove(GenerativeAIAssetTagHandle);
	GenerativeAIAssetTagHandle.Reset();
	ProvenanceAccess.Reset();
}

void FAssetProvenanceModule::RegisterProvenanceStandard(FName InIdentifier, const TSharedRef<IProvenanceStandard>& InProvenanceStandard)
{
	const bool bAlreadyContained = RegisteredStandards.ContainsByPredicate([InIdentifier](const FProvenanceStandardRef& Info)
	{
		return Info.Identifier == InIdentifier;
	});
	if (ensure(!bAlreadyContained))
	{
		RegisteredStandards.Emplace(InIdentifier, InProvenanceStandard);
	}
}

void FAssetProvenanceModule::UnregisterProvenanceStandard(FName InIdentifier)
{
	const int32 Index = RegisteredStandards.IndexOfByPredicate([InIdentifier](const FProvenanceStandardRef& Info)
	{
		return Info.Identifier == InIdentifier;
	});
	if (ensure(RegisteredStandards.IsValidIndex(Index)))
	{
		RegisteredStandards.RemoveAt(Index);
	}
}

TOptional<FProvenanceStandardRef> FAssetProvenanceModule::GetDefaultStandard() const
{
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

