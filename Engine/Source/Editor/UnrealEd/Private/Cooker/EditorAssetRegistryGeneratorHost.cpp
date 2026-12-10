// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cooker/EditorAssetRegistryGeneratorHost.h"

#include "CollectionManagerModule.h"
#include "CollectionManagerTypes.h"
#include "Engine/AssetManager.h"
#include "Engine/ContentEncryptionConfig.h"
#include "GameDelegates.h"
#include "ICollectionContainer.h"
#include "ICollectionManager.h"
#include "Templates/Function.h"

namespace UE::Cook
{

void FEditorAssetRegistryGeneratorHost::UpdateManagementDatabase(ICookInfo& CookInfo)
{
	UAssetManager::Get().UpdateManagementDatabase(&CookInfo);
}

bool FEditorAssetRegistryGeneratorHost::GetPackageChunkIds(FName PackageName, const ITargetPlatform* TargetPlatform, TConstArrayView<int32> ExistingChunkIds, TArray<int32>& OutChunkIds)
{
	return UAssetManager::Get().GetPackageChunkIds(PackageName, TargetPlatform, ExistingChunkIds, OutChunkIds);
}

void FEditorAssetRegistryGeneratorHost::UpdateCachedChunkMapAfterCook(const TSet<FName>& CookedPackages, const TSet<FName>& StartupPackages)
{
	UAssetManager::Get().UpdateCachedChunkMapAfterCook(CookedPackages, StartupPackages);
}

void FEditorAssetRegistryGeneratorHost::GetPakChunkIdToStringMapping(TMap<int32, FString>& OutMapping)
{
	UAssetManager::Get().GetPakChunkIdToStringMapping(OutMapping);
}

FName FEditorAssetRegistryGeneratorHost::GetUniqueAssetRegistryName(int32 ChunkId) const
{
	return UAssetManager::Get().GetUniqueAssetRegistryName(ChunkId);
}

void FEditorAssetRegistryGeneratorHost::SetAssignLayerChunk(FAssignLayerChunk* Assign)
{
	FGameDelegates::Get().GetAssignLayerChunkDelegate() = FAssignLayerChunkDelegate::CreateStatic(Assign);
}

void FEditorAssetRegistryGeneratorHost::AssignLayerChunk(const TMap<FName, FString>* ChunkManifest, const FString& Platform, int32 ChunkIndex, int32& OutChunkLayer)
{
	FGameDelegates::Get().GetAssignLayerChunkDelegate().ExecuteIfBound(ChunkManifest, Platform, ChunkIndex, OutChunkLayer);
}

FName FEditorAssetRegistryGeneratorHost::GetEncryptionKeyAssetTagName() const
{
	return UAssetManager::GetEncryptionKeyAssetTagName();
}

FGuid FEditorAssetRegistryGeneratorHost::GetChunkEncryptionKeyGuid(int32 ChunkId) const
{
	return UAssetManager::Get().GetChunkEncryptionKeyGuid(ChunkId);
}

TSet<int32> FEditorAssetRegistryGeneratorHost::GetEncryptedChunkIDsForPackage(FName PackageName) const
{
	return UAssetManager::Get().GetEncryptedChunkIDsForPackage(PackageName);
}

int32 FEditorAssetRegistryGeneratorHost::GetContentEncryptionGroupChunkID(FName GroupName) const
{
	return UAssetManager::Get().GetContentEncryptionGroupChunkID(GroupName);
}

void FEditorAssetRegistryGeneratorHost::EnumerateContentEncryptionGroups(TFunctionRef<void(FName GroupName, const TSet<FName>& PackageNames, const TSet<FString>& NonAssetFiles)> Visitor)
{
	FContentEncryptionConfig Config;
	UAssetManager::Get().GetContentEncryptionConfig(Config);
	for (const TPair<FName, FContentEncryptionConfig::FGroup>& Group : Config.GetPackageGroupMap())
	{
		Visitor(Group.Key, Group.Value.PackageNames, Group.Value.NonAssetFiles);
	}
}

void FEditorAssetRegistryGeneratorHost::GetCollectionNames(TArray<FName>& OutNames) const
{
	TArray<FCollectionNameType> Collections;
	FCollectionManagerModule::GetModule().Get().GetProjectCollectionContainer()->GetCollections(Collections);
	for (const FCollectionNameType& Collection : Collections)
	{
		OutNames.AddUnique(Collection.Name);
	}
}

void FEditorAssetRegistryGeneratorHost::GetAssetsInCollection(FName CollectionName, TArray<FSoftObjectPath>& OutAssets) const
{
	FCollectionManagerModule::GetModule().Get().GetProjectCollectionContainer()->GetAssetsInCollection(CollectionName, ECollectionShareType::CST_All, OutAssets);
}

void FEditorAssetRegistryGeneratorHost::PreSaveAssetRegistry(const ITargetPlatform* TargetPlatform, const TSet<FName>& CookedPackages)
{
	UAssetManager::Get().PreSaveAssetRegistry(TargetPlatform, CookedPackages);
}

void FEditorAssetRegistryGeneratorHost::PostSaveAssetRegistry()
{
	UAssetManager::Get().PostSaveAssetRegistry();
}

} // namespace UE::Cook
