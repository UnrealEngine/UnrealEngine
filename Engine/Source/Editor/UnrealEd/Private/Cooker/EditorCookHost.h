// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Cooker/CookHost.h"
#include "Cooker/EditorAssetRegistryGeneratorHost.h"

namespace UE::Cook
{

class FEditorCookHost final : public ICookHost
{
public:
	virtual void SkipShaderCompilation(bool bSkip) override;
	virtual void SetAllowForIncompleteShaderMaps(bool bAllow) override;
	virtual bool IsCompilingShaders() const override;
	virtual int32 GetNumRemainingShaderJobs() const override;
	virtual void ProcessAsyncShaderResults(float TimeSlice) override;
	virtual void OnMachineResourcesChanged(int32 NumCores, int32 NumCoresIncludingHyperthreads) override;
	virtual const FGuid& GetMaterialShaderMapDDCGuid() const override;
	virtual const FGuid& GetGlobalShaderMapDDCGuid() const override;
	virtual void WriteShaderStats() override;
	virtual TSharedPtr<FJsonObject> GetShaderCompilerStats() const override;
	virtual FString GetAbsoluteShaderDebugInfoDirectory() const override;
	virtual void RecompileGlobalShaders(const FString& PlatformName, bool bChangedOnly, const FString& OutputDirectory) override;
	virtual TUniquePtr<IShaderRecompileRequest> ReadShaderRecompileRequest(const FString& PlatformName, FArchive& Ar) override;
	virtual bool RecompileChangedShaders(const FString& PlatformName) override;
	virtual int32 RunShaderPipelineCacheTools(const FString& Args) override;
	virtual IMPCollector* CreateShaderStatsCollector(bool bDirector) override;
	virtual void ShutdownShaderCompilers(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TConstArrayView<FString> MetadataDirectories) override;

	virtual void ProcessAsyncAssetTasks(TFunctionRef<void(UPackage*, bool)> PackageScope) override;
	virtual void TickCookObjects(float DeltaSeconds, bool bCookComplete) override;

	virtual bool IsMapClass(const UClass* Class) const override;
	virtual void LoadMapListFromIni(const FString& Section, TArray<FString>& OutMaps) override;
	virtual UObject* FindMap(UPackage* Package) override;
	virtual void FixupLoadedMap(UObject* Map) override;
	virtual void CollectMapTilesToCook(UObject* Map, TArray<FString>& OutPackages) override;

	virtual bool BeginMapValidation(UObject* Map) override;
	virtual void CheckMap(UObject* Map) override;
	virtual void EndMapValidation(UObject* Map) override;

	virtual bool BeginMapSaves(UObject* Map, bool& bOutForced) override;
	virtual void EndMapSaves(UObject* Map, bool bForced) override;

	virtual FSavePackageResultStruct SavePackage(UPackage* Package, UObject* Asset, const TCHAR* Filename, const FSavePackageArgs& SaveArgs) override;
	virtual UE::Tasks::TTask<FSavePackageResultStruct> SavePackageAsync(UPackage* Package, UObject* Asset, const TCHAR* Filename, const FSavePackageArgs& SaveArgs) override;

	virtual bool VerifyCanCookPackage(ICookInfo* CookInfo, FName PackageName, bool bLogError) const override;
	virtual bool ShouldCookForPlatform(const UPackage* Package, const ITargetPlatform* TargetPlatform) const override;
	virtual bool ShouldCookForPlatformBeforeLoad(FName PackageName, uint32 PackageFlags, const ITargetPlatform* TargetPlatform) const override;
	virtual void ModifyCook(ICookInfo& CookInfo, TMap<FName, FPackageCookRule>& InOutRules) override;
	virtual void ModifyDLCCook(ICookInfo& CookInfo, TMap<FName, FPackageCookRule>& InOutRules) override;
	virtual void ModifyDLCBasePackages(const ITargetPlatform* TargetPlatform, TArray<FName>& InOutPackages, TSet<FName>& OutPackagesToClearResults) const override;
	virtual void ModifyCookReferences(FName PackageName, TArray<FName>& OutReferences) override;
	virtual bool HandleCookCommand(FStringView Token) override;
	virtual bool BroadcastModifyCookDelegate(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TArray<FName>& InOutPackagesToCook, TArray<FName>& InOutPackagesToNeverCook) override;

	virtual void AddBlueprintCompileDependencies(const UPackage* Package, TArray<FCookDependency>& OutDependencies) override;

	virtual bool FindProjectPackages(const FString& Wildcard, bool bMapsOnly, bool bNoDeveloperPackages, TArray<FString>& OutFilenames) override;

	virtual const FString& GetCachedEditorThumbnailsFilename() const override;
	virtual void SaveEditorThumbnails(const FString& Filename, TArray<FAssetData>& Assets) override;

	virtual void ExecDeferredCommands() override;
	virtual void ExecConsoleCommand(const TCHAR* Command) override;
	virtual FString GetCookWorkerExecutablePath() const override;
	virtual bool WasLaunchedByEditor() const override;

	virtual IAssetRegistryGeneratorHost& GetAssetRegistryGeneratorHost() override;

private:
	FEditorAssetRegistryGeneratorHost AssetRegistryGeneratorHost;
};

} // namespace UE::Cook
