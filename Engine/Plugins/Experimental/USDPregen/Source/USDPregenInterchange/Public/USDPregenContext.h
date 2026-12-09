// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InterchangeUsdContext.h"
#include "USDPregenInterchangeModule.h"
#include "USDPregenWrapper.h"
#include "UsdPregenWrappers/StoragePlugin.h"
#include "UsdPregenWrappers/SceneDiscovery.h"

#include "CoreMinimal.h"

#include "USDPregenContext.generated.h"

/**
 * Pregen-aware USD context that overrides asset node UID generation to produce stable,
 * target-remapped UIDs. This causes all instances of the same pregen target to converge
 * to the same node UID, achieving deduplication.
 *
 * Set as the USD context on SourceData (via the standard "USD" tag) in place of
 * the base UInterchangeUsdContext.
 */
UCLASS()
class USDPREGENINTERCHANGE_API UUSDPregenContext : public UInterchangeUsdContext
{
	GENERATED_BODY()

public:
	virtual FString MakeAssetNodeUid(const UE::FUsdPrim& Prim, const FString& Prefix = FString(), const FString& Suffix = FString()) const override;

	// Drops the cached discovery results on top of the base reset. The base
	// calls this from Initialize() at the start of every translation, so each
	// translation re-runs discovery with the current translator settings
	// instead of reusing results computed with whatever settings were active
	// on a previous translation (e.g. before the user edited them in the
	// import options dialog).
	virtual void Reset() override;

	// Runs the pregen discovery stage if it hasn't already been run for
	// this context. Idempotent
	bool EnsureDiscoveryComplete() const;

	// Returns the SceneDiscovery wrapper populated by
	// EnsureDiscoveryComplete, or null when discovery hasn't run yet
	// (or couldn't be set up)
	TSharedPtr<UE::UsdPregen::FSceneDiscovery> GetSceneDiscovery() const;

	// Returns the prim-path -> TargetUid map populated by
	// EnsureDiscoveryComplete. Returns an empty map when discovery
	// hasn't run yet
	const UE::UsdPregen::FSceneDiscovery::ResultMap& GetSceneDiscoveryResults() const;

	// Returns the effective discovery options that discovery actually ran
	// with: InputDiscoveryOptions overlaid with the live translator settings
	// (see EnsureDiscoveryComplete). Default-constructed until discovery runs.
	const FPregenDiscoveryOptions& GetEffectiveDiscoveryOptions() const;

public:
	// Storage plugin used for GetPackageSubPathForUAsset
	UE::UsdPregen::FStoragePlugin Storage;

	// When non-empty, only prims whose owning pregen target's UID string matches
	// this value are processed by the pipeline / accumulated into manifests.
	// Every other factory node is disabled. Empty = process every discovered target
	// (default editor behavior).
	FString AllowedTargetUid;

	// Pregen-specific discovery inputs captured at ImportFile time.
	// EnsureDiscoveryComplete combines these with the current per-instance
	// translator settings (the same object the schema handlers read, and the
	// one the import options dialog edits) to produce the actual
	// DiscoveryOptions used for the traversal.
	FPregenDiscoveryOptions InputDiscoveryOptions;

private:
	// Populated lazily by EnsureDiscoveryComplete. Mutable so the
	// const MakeAssetNodeUid override can trigger initialization.
	mutable TSharedPtr<UE::UsdPregen::FSceneDiscovery> SceneDiscovery;
	mutable UE::UsdPregen::FSceneDiscovery::ResultMap SceneDiscoveryResults;
	mutable FPregenDiscoveryOptions EffectiveDiscoveryOptions;
	mutable bool bDiscoveryComplete = false;
};
