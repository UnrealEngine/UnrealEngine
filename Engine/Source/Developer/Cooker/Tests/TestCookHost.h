// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Cooker/AssetRegistryGeneratorHost.h"
#include "Cooker/CookHost.h"
#include "Containers/UnrealString.h"
#include "Misc/Guid.h"

namespace UE::Cook::Tests
{

// Chunking and encryption host of a project that has neither.
class FTestAssetRegistryGeneratorHost final : public IAssetRegistryGeneratorHost
{
public:
	void UpdateManagementDatabase(ICookInfo& CookInfo) override;
	bool GetPackageChunkIds(FName PackageName, const ITargetPlatform* TargetPlatform, TConstArrayView<int32> ExistingChunkIds, TArray<int32>& OutChunkIds) override;
	void UpdateCachedChunkMapAfterCook(const TSet<FName>& CookedPackages, const TSet<FName>& StartupPackages) override;
	void GetPakChunkIdToStringMapping(TMap<int32, FString>& OutMapping) override;
	FName GetUniqueAssetRegistryName(int32 ChunkId) const override;
	void SetAssignLayerChunk(FAssignLayerChunk* Assign) override;
	void AssignLayerChunk(const TMap<FName, FString>* ChunkManifest, const FString& Platform, int32 ChunkIndex, int32& OutChunkLayer) override;
	FName GetEncryptionKeyAssetTagName() const override;
	FGuid GetChunkEncryptionKeyGuid(int32 ChunkId) const override;
	TSet<int32> GetEncryptedChunkIDsForPackage(FName PackageName) const override;
	int32 GetContentEncryptionGroupChunkID(FName GroupName) const override;
	void EnumerateContentEncryptionGroups(TFunctionRef<void(FName GroupName, const TSet<FName>& PackageNames, const TSet<FString>& NonAssetFiles)> Visitor) override;
	void PreSaveAssetRegistry(const ITargetPlatform* TargetPlatform, const TSet<FName>& CookedPackages) override;
	void PostSaveAssetRegistry() override;
};

// Cook host of a project without shaders, maps, an asset manager or an editor: packages are saved as they are.
class FTestCookHost final : public ICookHost
{
public:
	void SkipShaderCompilation(bool bSkip) override;
	void SetAllowForIncompleteShaderMaps(bool bAllow) override;
	bool IsCompilingShaders() const override;
	int32 GetNumRemainingShaderJobs() const override;
	void ProcessAsyncShaderResults(float TimeSlice) override;
	void OnMachineResourcesChanged(int32 NumCores, int32 NumCoresIncludingHyperthreads) override;
	const FGuid& GetMaterialShaderMapDDCGuid() const override;
	const FGuid& GetGlobalShaderMapDDCGuid() const override;
	void WriteShaderStats() override;
	TSharedPtr<FJsonObject> GetShaderCompilerStats() const override;
	FString GetAbsoluteShaderDebugInfoDirectory() const override;
	void RecompileGlobalShaders(const FString& PlatformName, bool bChangedOnly, const FString& OutputDirectory) override;
	TUniquePtr<IShaderRecompileRequest> ReadShaderRecompileRequest(const FString& PlatformName, FArchive& Ar) override;
	bool RecompileChangedShaders(const FString& PlatformName) override;
	int32 RunShaderPipelineCacheTools(const FString& Args) override;
	IMPCollector* CreateShaderStatsCollector(bool bDirector) override;
	void ShutdownShaderCompilers(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TConstArrayView<FString> MetadataDirectories) override;
	void ProcessAsyncAssetTasks(TFunctionRef<void(UPackage*, bool)> PackageScope) override;
	void TickCookObjects(float DeltaSeconds, bool bCookComplete) override;
	bool IsMapClass(const UClass* Class) const override;
	void LoadMapListFromIni(const FString& Section, TArray<FString>& OutMaps) override;
	UObject* FindMap(UPackage* Package) override;
	void FixupLoadedMap(UObject* Map) override;
	void CollectMapTilesToCook(UObject* Map, TArray<FString>& OutPackages) override;
	bool BeginMapValidation(UObject* Map) override;
	void CheckMap(UObject* Map) override;
	void EndMapValidation(UObject* Map) override;
	bool BeginMapSaves(UObject* Map, bool& bOutForced) override;
	void EndMapSaves(UObject* Map, bool bForced) override;
	FSavePackageResultStruct SavePackage(UPackage* Package, UObject* Asset, const TCHAR* Filename, const FSavePackageArgs& SaveArgs) override;
	UE::Tasks::TTask<FSavePackageResultStruct> SavePackageAsync(UPackage* Package, UObject* Asset, const TCHAR* Filename, const FSavePackageArgs& SaveArgs) override;
	bool VerifyCanCookPackage(ICookInfo* CookInfo, FName PackageName, bool bLogError) const override;
	bool ShouldCookForPlatform(const UPackage* Package, const ITargetPlatform* TargetPlatform) const override;
	bool ShouldCookForPlatformBeforeLoad(FName PackageName, uint32 PackageFlags, const ITargetPlatform* TargetPlatform) const override;
	void ModifyCook(ICookInfo& CookInfo, TMap<FName, FPackageCookRule>& InOutRules) override;
	void ModifyDLCCook(ICookInfo& CookInfo, TMap<FName, FPackageCookRule>& InOutRules) override;
	void ModifyDLCBasePackages(const ITargetPlatform* TargetPlatform, TArray<FName>& InOutPackages, TSet<FName>& OutPackagesToClearResults) const override;
	void ModifyCookReferences(FName PackageName, TArray<FName>& OutReferences) override;
	bool HandleCookCommand(FStringView Token) override;
	bool BroadcastModifyCookDelegate(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TArray<FName>& InOutPackagesToCook, TArray<FName>& InOutPackagesToNeverCook) override;
	void AddBlueprintCompileDependencies(const UPackage* Package, TArray<FCookDependency>& OutDependencies) override;
	bool FindProjectPackages(const FString& Wildcard, bool bMapsOnly, bool bNoDeveloperPackages, TArray<FString>& OutFilenames) override;
	const FString& GetCachedEditorThumbnailsFilename() const override;
	void SaveEditorThumbnails(const FString& Filename, TArray<FAssetData>& Assets) override;
	void ExecDeferredCommands() override;
	void ExecConsoleCommand(const TCHAR* Command) override;
	FString GetCookWorkerExecutablePath() const override;
	bool WasLaunchedByEditor() const override;
	IAssetRegistryGeneratorHost& GetAssetRegistryGeneratorHost() override;

private:
	FTestAssetRegistryGeneratorHost GeneratorHost;
	FGuid ShaderMapGuid;
	FString ThumbnailsFilename;
};

} // namespace UE::Cook::Tests
