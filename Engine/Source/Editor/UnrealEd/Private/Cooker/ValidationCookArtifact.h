// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Cooker/CookArtifact.h"
#include "IO/IoHash.h"

struct FAssetData;
class UCookOnTheFlyServer;

namespace UE::Cook
{

/**
 * CookArtifact that stores information related to incremental source package validation during incremental cooking.
 * 
 * @note Most incremental validation is handled automatically, as incremental cooking only loads/validates changed packages, however things made up of multiple 
 *       source packages (like worlds) need special handling since validation runs on load, so before things like world cell generation have run during save.
 */
class FValidationCookArtifact : public ICookArtifact
{
public:
	explicit FValidationCookArtifact(UCookOnTheFlyServer& InCOTFS);

	virtual FString GetArtifactName() const override;
	virtual FConfigFile CalculateCurrentSettings(ICookInfo& CookInfo, const ITargetPlatform* TargetPlatform) override;
	virtual void CompareSettings(UE::Cook::Artifact::FCompareSettingsContext& Context) override;
	virtual void OnInvalidate(const ITargetPlatform* TargetPlatform) override;
	virtual void OnFullRecook(const ITargetPlatform* TargetPlatform) override;
	virtual void UpdateOplogPackages(UE::Cook::Artifact::FUpdateOplogPackagesContext& Context) override;

	/**
	 * Given the complete set of external actors associated with the given world package, filter the set down to only the external actors that need validation.
	 * 
	 * @param WorldPackageName		The name of the world package that contains the actors objects.
	 * @param InOutExternalActors	The set of external actors to filter.
	 * @param bUpdateCache			If set, update the current state with the data for InOutExternalActors, so that the next call to FilterExternalActorsToValidate will use that as its base data for comparison.
	 */
	void FilterExternalActorsToValidate(const FName WorldPackageName, TArray<FAssetData>& InOutExternalActors, const bool bUpdateCache = true);

	/**
	 * Clear any incremental validation state for the given package (eg, if it failed validation).
	 */
	void MarkPackageRequiresFullValidation(const FName PackageName);

private:
	bool IsAssetValidationEnabledForCook() const;

	void InvalidateCache(const ITargetPlatform* TargetPlatform);

	struct FArtifactData
	{
		/** World Package -> External Actor Package -> Hash */
		TMap<FName, TMap<FName, FIoHash>> WorldValidationCache;

		/** FApp::GetBuildVersion() that was used when we last ran asset validation (@see IsAssetValidationEnabledForCook) */
		FString LastAssetValidationBuildVersion;

		/** Not serialized */
		FString Filename;
	};

	bool LoadCookArtifactFile(UE::Cook::Artifact::FCompareSettingsContext& Context, FArtifactData& PlatformArtifactData);
	bool SaveCookArtifactFile(FArtifactData& PlatformArtifactData);

	UCookOnTheFlyServer& COTFS;
	FString CurrentBuildVersion;
	bool bIsIncrementalWorldValidationEnabled = false;

	TSortedMap<const ITargetPlatform*, FArtifactData> PerPlatformData;
};

} // namespace UE::Cook
