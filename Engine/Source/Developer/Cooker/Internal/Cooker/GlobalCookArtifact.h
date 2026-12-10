// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetRegistry/AssetRegistryState.h"
#include "Containers/Map.h"
#include "Cooker/CookArtifact.h"
#include "Templates/UniquePtr.h"

class ITargetPlatform;
namespace UE::Cook { class FCookDirector; }

namespace UE::Cook
{

/**
 * CookArtifact that triggers a recook of all packages if any of the global settings that affect all
 * packages change. This artifact is also responsible for incremental cook's load of the AssetRegistry artifact.
 */
class FGlobalCookArtifact : public ICookArtifact
{
public:
	FGlobalCookArtifact(FCookDirector& InCooker);

	FString GetArtifactName() const override;
	bool RegisterOnCookWorker() const override { return true; };
	FConfigFile CalculateCurrentSettings(ICookInfo& CookInfo, const ITargetPlatform* TargetPlatform) override;
	void CompareSettings(Artifact::FCompareSettingsContext& Context) override;
	void UpdateOplogPackages(Artifact::FUpdateOplogPackagesContext& Context) override;
	void AppendPackageMetadata(Artifact::FAppendPackageMetaDataContext& Context) override;
	void StoreDataInOplog(Artifact::FStoreDataInOplogContext& Context) override;

	TUniquePtr<FAssetRegistryState> DetachAssetRegistry(const ITargetPlatform* TargetPlatform);

private:
	bool TryLoadPreviousAssetRegistry(Artifact::FCompareSettingsContext& Context);

	FCookDirector& Cooker;
	/**
	 * This artifact holds the PreviousAssetRegistries loaded from disk for a short time during StartCookByTheBook
	 * or StartCookOnTheFly. It relinquishes them to the AssetRegistryGenerator during PopulateCookedPackages.
	 */
	TMap<const ITargetPlatform*, TUniquePtr<FAssetRegistryState>> PreviousAssetRegistries;
};


} // namespace UE::Cook