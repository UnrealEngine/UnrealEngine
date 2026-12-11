// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Cooker/IAssetRegistryGeneratorHost.h"
#include "Cooker/ICookHost.h"
#include "Misc/Guid.h"

#define UE_API COOKER_API

namespace UE::Cook
{

/** Chunking and encryption host of a project that has neither. */
class FDefaultAssetRegistryGeneratorHost final : public IAssetRegistryGeneratorHost
{
public:
	UE_API void UpdateManagementDatabase(ICookInfo& CookInfo) override;
	UE_API bool GetPackageChunkIds(FName PackageName, const ITargetPlatform* TargetPlatform, TConstArrayView<int32> ExistingChunkIds, TArray<int32>& OutChunkIds) override;
	UE_API void UpdateCachedChunkMapAfterCook(const TSet<FName>& CookedPackages, const TSet<FName>& StartupPackages) override;
	UE_API void GetPakChunkIdToStringMapping(TMap<int32, FString>& OutMapping) override;
	UE_API FName GetUniqueAssetRegistryName(int32 ChunkId) const override;
	UE_API void SetAssignLayerChunk(FAssignLayerChunk* Assign) override;
	UE_API void AssignLayerChunk(const TMap<FName, FString>* ChunkManifest, const FString& Platform, int32 ChunkIndex, int32& OutChunkLayer) override;
	UE_API FName GetEncryptionKeyAssetTagName() const override;
	UE_API FGuid GetChunkEncryptionKeyGuid(int32 ChunkId) const override;
	UE_API TSet<int32> GetEncryptedChunkIDsForPackage(FName PackageName) const override;
	UE_API int32 GetContentEncryptionGroupChunkID(FName GroupName) const override;
	UE_API void EnumerateContentEncryptionGroups(TFunctionRef<void(FName GroupName, const TSet<FName>& PackageNames, const TSet<FString>& NonAssetFiles)> Visitor) override;
	UE_API void GetCollectionNames(TArray<FName>& OutNames) const override;
	UE_API void GetAssetsInCollection(FName CollectionName, TArray<FSoftObjectPath>& OutAssets) const override;
	UE_API void PreSaveAssetRegistry(const ITargetPlatform* TargetPlatform, const TSet<FName>& CookedPackages) override;
	UE_API void PostSaveAssetRegistry() override;

private:
	FAssignLayerChunk* AssignLayer = nullptr;
};

/**
 * Cook host of a process without maps, an asset manager or an editor: packages are saved as they are, and the workers of
 * a multiprocess cook run the executable of the process. It adds no game default or input packages: the engine settings
 * that name them belong to a runtime with Engine, and a game without Engine lists what it cooks.
 */
class FDefaultCookHost : public ICookHost
{
public:
	UE_API void ProcessAsyncAssetTasks(TFunctionRef<void(UPackage*, bool)> PackageScope) override;
	UE_API void TickCookObjects(float DeltaSeconds, bool bCookComplete) override;
	UE_API bool IsMapClass(const UClass* Class) const override;
	UE_API void LoadMapListFromIni(const FString& Section, TArray<FString>& OutMaps) override;
	UE_API UObject* FindMap(UPackage* Package) override;
	UE_API void FixupLoadedMap(UObject* Map) override;
	UE_API void CollectMapTilesToCook(UObject* Map, TArray<FString>& OutPackages) override;
	UE_API bool BeginMapValidation(UObject* Map) override;
	UE_API void CheckMap(UObject* Map) override;
	UE_API void EndMapValidation(UObject* Map) override;
	UE_API bool BeginMapSaves(UObject* Map, bool& bOutForced) override;
	UE_API void EndMapSaves(UObject* Map, bool bForced) override;
	UE_API FSavePackageResultStruct SavePackage(UPackage* Package, UObject* Asset, const TCHAR* Filename, const FSavePackageArgs& SaveArgs) override;
	UE_API UE::Tasks::TTask<FSavePackageResultStruct> SavePackageAsync(UPackage* Package, UObject* Asset, const TCHAR* Filename, const FSavePackageArgs& SaveArgs) override;
	UE_API bool VerifyCanCookPackage(ICookInfo* CookInfo, FName PackageName, bool bLogError) const override;
	UE_API bool ShouldCookForPlatform(const UPackage* Package, const ITargetPlatform* TargetPlatform) const override;
	UE_API bool ShouldCookForPlatformBeforeLoad(FName PackageName, uint32 PackageFlags, const ITargetPlatform* TargetPlatform) const override;
	UE_API void ModifyCook(ICookInfo& CookInfo, TMap<FName, FPackageCookRule>& InOutRules) override;
	UE_API void ModifyDLCCook(ICookInfo& CookInfo, TMap<FName, FPackageCookRule>& InOutRules) override;
	UE_API void ModifyDLCBasePackages(const ITargetPlatform* TargetPlatform, TArray<FName>& InOutPackages, TSet<FName>& OutPackagesToClearResults) const override;
	UE_API void ModifyCookReferences(FName PackageName, TArray<FName>& OutReferences) override;
	UE_API bool HandleCookCommand(FStringView Token) override;
	UE_API bool BroadcastModifyCookDelegate(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TArray<FName>& InOutPackagesToCook, TArray<FName>& InOutPackagesToNeverCook) override;
	UE_API void AddBlueprintCompileDependencies(const UPackage* Package, TArray<FCookDependency>& OutDependencies) override;
	UE_API void GetGameDefaultObjects(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TMap<FName, TArray<FName>>& OutGameDefaultObjects) const override;
	UE_API void GetInputPackages(TArray<FString>& OutPackages) const override;
	UE_API bool FindProjectPackages(const FString& Wildcard, bool bMapsOnly, bool bNoDeveloperPackages, TArray<FString>& OutFilenames) override;
	UE_API const FString& GetCachedEditorThumbnailsFilename() const override;
	UE_API void SaveEditorThumbnails(const FString& Filename, TArray<FAssetData>& Assets) override;
	UE_API void ExecDeferredCommands() override;
	UE_API void ExecConsoleCommand(const TCHAR* Command) override;
	UE_API FString GetCookWorkerExecutablePath() const override;
	UE_API bool WasLaunchedByEditor() const override;
	UE_API IAssetRegistryGeneratorHost& GetAssetRegistryGeneratorHost() override;

private:
	FDefaultAssetRegistryGeneratorHost GeneratorHost;
	FString ThumbnailsFilename;
};

} // namespace UE::Cook

#undef UE_API
