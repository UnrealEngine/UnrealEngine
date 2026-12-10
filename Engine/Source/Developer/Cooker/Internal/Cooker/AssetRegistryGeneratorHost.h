// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ContainersFwd.h"
#include "CoreTypes.h"
#include "Templates/FunctionFwd.h"

class FName;
class ITargetPlatform;
struct FGuid;
struct FSoftObjectPath;
namespace UE::Cook { class ICookInfo; }

namespace UE::Cook
{

/** The game's chunk and encryption rules that the cooked asset registry and chunk manifests are built from. The editor forwards them to the asset manager. */
class IAssetRegistryGeneratorHost
{
public:
	using FAssignLayerChunk = void(const TMap<FName, FString>* ChunkManifest, const FString& Platform, int32 ChunkIndex, int32& OutChunkLayer);

	virtual ~IAssetRegistryGeneratorHost() = default;

	virtual void UpdateManagementDatabase(ICookInfo& CookInfo) = 0;
	virtual bool GetPackageChunkIds(FName PackageName, const ITargetPlatform* TargetPlatform, TConstArrayView<int32> ExistingChunkIds, TArray<int32>& OutChunkIds) = 0;
	virtual void UpdateCachedChunkMapAfterCook(const TSet<FName>& CookedPackages, const TSet<FName>& StartupPackages) = 0;
	virtual void GetPakChunkIdToStringMapping(TMap<int32, FString>& OutMapping) = 0;
	virtual FName GetUniqueAssetRegistryName(int32 ChunkId) const = 0;

	/** Replaces the game's layer chunk delegate, which AssignLayerChunk executes. */
	virtual void SetAssignLayerChunk(FAssignLayerChunk* Assign) = 0;
	virtual void AssignLayerChunk(const TMap<FName, FString>* ChunkManifest, const FString& Platform, int32 ChunkIndex, int32& OutChunkLayer) = 0;

	virtual FName GetEncryptionKeyAssetTagName() const = 0;
	virtual FGuid GetChunkEncryptionKeyGuid(int32 ChunkId) const = 0;
	virtual TSet<int32> GetEncryptedChunkIDsForPackage(FName PackageName) const = 0;
	virtual int32 GetContentEncryptionGroupChunkID(FName GroupName) const = 0;
	virtual void EnumerateContentEncryptionGroups(TFunctionRef<void(FName GroupName, const TSet<FName>& PackageNames, const TSet<FString>& NonAssetFiles)> Visitor) = 0;

	/** The project's asset collections, which the cooked asset registry can tag assets with. */
	virtual void GetCollectionNames(TArray<FName>& OutNames) const = 0;
	virtual void GetAssetsInCollection(FName CollectionName, TArray<FSoftObjectPath>& OutAssets) const = 0;

	virtual void PreSaveAssetRegistry(const ITargetPlatform* TargetPlatform, const TSet<FName>& CookedPackages) = 0;
	virtual void PostSaveAssetRegistry() = 0;
};

} // namespace UE::Cook
