// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Commandlets/Commandlet.h"
#include "JoinCookOutputsCommandlet.generated.h"

class FAssetRegistryState;
class FCookedPackageStore;
class ITargetPlatform;

/**
 * -run=JoinCookOutputsCommandlet
 *
 * Merges the AssetRegistry data of one or more cooked UEFN module Zen snapshots into a base cook.
 * The module snapshots have already been imported into the local Zen server. This commandlet loads each module's
 * DevelopmentAssetRegistry.bin (from disk when present, otherwise from the imported oplog via the
 * Zen package store), appends them onto the base cook's registry, and writes the combined
 * Development and runtime registries back into the base cook's Metadata folder. The associated
 * CookMetadata.ucookmeta is re-stamped with the new Development registry hash so staging accepts it.
 *
 * @param BaseCookDir     Base cooked platform directory (contains <ProjectName>/Metadata and, for the
 *                        Zen fallback, ue.projectstore). The merged registries are written here.
 * @param ModuleStoreDirs ';'-separated list of per-module cooked directories, each containing a
 *                        ue.projectstore for that module's imported oplog. Optional; when empty the
 *                        base registry is simply rewritten unchanged.
 * @param Platform        Cooked platform folder name (e.g. WindowsClient). Used to resolve the target
 *                        platform for serialization options.
 * @param ProjectName     Project name; defaults to the current project when omitted.
 */
UCLASS(CustomConstructor, config = Editor)
class UJoinCookOutputsCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UJoinCookOutputsCommandlet(const FObjectInitializer& ObjectInitializer)
		: Super(ObjectInitializer)
	{
		LogToConsole = true;
	}

	virtual int32 Main(const FString& Params) override;

private:
	/**
	 * Loads a module's cooked AssetRegistry into OutState for merging. Tries, in order:
	 *   1. a loose DevelopmentAssetRegistry.bin on disk (ForDevelopment),
	 *   2. the DevelopmentAssetRegistry.bin chunk in the cook's Zen oplog (ForDevelopment),
	 *   3. the module's RUNTIME AssetRegistry.bin from the Zen oplog (ForGame) — the expected source for
	 *      cloud-cooked UEFN GameFeature modules, which ship no DevelopmentAssetRegistry.bin.
	 * The module's own AssetRegistry.bin is only read; it is never modified. Returns false when no registry
	 * is available from any source.
	 */
	bool LoadDevelopmentAssetRegistry(const FString& CookedDir, const FString& DevArClientPath, FAssetRegistryState& OutState) const;

	/**
	 * Runtime-AR fallback for (3): enumerates the oplog's file listing (FZenStoreHttpClient::GetFiles) to find
	 * the single runtime AssetRegistry.bin (its parent directory carries a per-module GUID), reads that chunk,
	 * and loads it ForGame. Returns false when the store has no Zen client or no runtime AssetRegistry.bin.
	 */
	bool LoadRuntimeAssetRegistryFromStore(FCookedPackageStore& PackageStore, FAssetRegistryState& OutState) const;

	/** Writes the combined Development + runtime registries into MetadataDir and re-stamps CookMetadata. */
	bool SaveCombinedAssetRegistries(FAssetRegistryState& CombinedState, const FString& MetadataDir, ITargetPlatform* TargetPlatform) const;

	FString ProjectName;
};
