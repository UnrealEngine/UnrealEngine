// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Cooker/IAssetRegistryGeneratorHost.h"

namespace UE::Cook
{

class FEditorAssetRegistryGeneratorHost final : public IAssetRegistryGeneratorHost
{
public:
	virtual void UpdateManagementDatabase(ICookInfo& CookInfo) override;
	virtual bool GetPackageChunkIds(FName PackageName, const ITargetPlatform* TargetPlatform, TConstArrayView<int32> ExistingChunkIds, TArray<int32>& OutChunkIds) override;
	virtual void UpdateCachedChunkMapAfterCook(const TSet<FName>& CookedPackages, const TSet<FName>& StartupPackages) override;
	virtual void GetPakChunkIdToStringMapping(TMap<int32, FString>& OutMapping) override;
	virtual FName GetUniqueAssetRegistryName(int32 ChunkId) const override;

	virtual void SetAssignLayerChunk(FAssignLayerChunk* Assign) override;
	virtual void AssignLayerChunk(const TMap<FName, FString>* ChunkManifest, const FString& Platform, int32 ChunkIndex, int32& OutChunkLayer) override;

	virtual FName GetEncryptionKeyAssetTagName() const override;
	virtual FGuid GetChunkEncryptionKeyGuid(int32 ChunkId) const override;
	virtual TSet<int32> GetEncryptedChunkIDsForPackage(FName PackageName) const override;
	virtual int32 GetContentEncryptionGroupChunkID(FName GroupName) const override;
	virtual void EnumerateContentEncryptionGroups(TFunctionRef<void(FName GroupName, const TSet<FName>& PackageNames, const TSet<FString>& NonAssetFiles)> Visitor) override;

	virtual void GetCollectionNames(TArray<FName>& OutNames) const override;
	virtual void GetAssetsInCollection(FName CollectionName, TArray<FSoftObjectPath>& OutAssets) const override;

	virtual void PreSaveAssetRegistry(const ITargetPlatform* TargetPlatform, const TSet<FName>& CookedPackages) override;
	virtual void PostSaveAssetRegistry() override;
};

} // namespace UE::Cook
