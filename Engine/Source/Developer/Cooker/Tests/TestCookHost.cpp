// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "TestCookHost.h"

#include "Dom/JsonObject.h"
#include "Tasks/Task.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace UE::Cook::Tests
{

void FTestAssetRegistryGeneratorHost::UpdateManagementDatabase(ICookInfo& CookInfo)
{
}

bool FTestAssetRegistryGeneratorHost::GetPackageChunkIds(FName PackageName, const ITargetPlatform* TargetPlatform, TConstArrayView<int32> ExistingChunkIds, TArray<int32>& OutChunkIds)
{
	OutChunkIds.Append(ExistingChunkIds);
	return true;
}

void FTestAssetRegistryGeneratorHost::UpdateCachedChunkMapAfterCook(const TSet<FName>& CookedPackages, const TSet<FName>& StartupPackages)
{
}

void FTestAssetRegistryGeneratorHost::GetPakChunkIdToStringMapping(TMap<int32, FString>& OutMapping)
{
}

FName FTestAssetRegistryGeneratorHost::GetUniqueAssetRegistryName(int32 ChunkId) const
{
	return NAME_None;
}

void FTestAssetRegistryGeneratorHost::SetAssignLayerChunk(FAssignLayerChunk* Assign)
{
}

void FTestAssetRegistryGeneratorHost::AssignLayerChunk(const TMap<FName, FString>* ChunkManifest, const FString& Platform, int32 ChunkIndex, int32& OutChunkLayer)
{
}

FName FTestAssetRegistryGeneratorHost::GetEncryptionKeyAssetTagName() const
{
	return NAME_None;
}

FGuid FTestAssetRegistryGeneratorHost::GetChunkEncryptionKeyGuid(int32 ChunkId) const
{
	return FGuid();
}

TSet<int32> FTestAssetRegistryGeneratorHost::GetEncryptedChunkIDsForPackage(FName PackageName) const
{
	return {};
}

int32 FTestAssetRegistryGeneratorHost::GetContentEncryptionGroupChunkID(FName GroupName) const
{
	return INDEX_NONE;
}

void FTestAssetRegistryGeneratorHost::EnumerateContentEncryptionGroups(TFunctionRef<void(FName GroupName, const TSet<FName>& PackageNames, const TSet<FString>& NonAssetFiles)> Visitor)
{
}

void FTestAssetRegistryGeneratorHost::PreSaveAssetRegistry(const ITargetPlatform* TargetPlatform, const TSet<FName>& CookedPackages)
{
}

void FTestAssetRegistryGeneratorHost::PostSaveAssetRegistry()
{
}

void FTestCookHost::SkipShaderCompilation(bool bSkip)
{
}

void FTestCookHost::SetAllowForIncompleteShaderMaps(bool bAllow)
{
}

bool FTestCookHost::IsCompilingShaders() const
{
	return false;
}

int32 FTestCookHost::GetNumRemainingShaderJobs() const
{
	return 0;
}

void FTestCookHost::ProcessAsyncShaderResults(float TimeSlice)
{
}

void FTestCookHost::OnMachineResourcesChanged(int32 NumCores, int32 NumCoresIncludingHyperthreads)
{
}

const FGuid& FTestCookHost::GetMaterialShaderMapDDCGuid() const
{
	return ShaderMapGuid;
}

const FGuid& FTestCookHost::GetGlobalShaderMapDDCGuid() const
{
	return ShaderMapGuid;
}

void FTestCookHost::WriteShaderStats()
{
}

TSharedPtr<FJsonObject> FTestCookHost::GetShaderCompilerStats() const
{
	return nullptr;
}

FString FTestCookHost::GetAbsoluteShaderDebugInfoDirectory() const
{
	return FString();
}

void FTestCookHost::RecompileGlobalShaders(const FString& PlatformName, bool bChangedOnly, const FString& OutputDirectory)
{
}

TUniquePtr<IShaderRecompileRequest> FTestCookHost::ReadShaderRecompileRequest(const FString& PlatformName, FArchive& Ar)
{
	return nullptr;
}

bool FTestCookHost::RecompileChangedShaders(const FString& PlatformName)
{
	return true;
}

int32 FTestCookHost::RunShaderPipelineCacheTools(const FString& Args)
{
	return 0;
}

IMPCollector* FTestCookHost::CreateShaderStatsCollector(bool bDirector)
{
	return nullptr;
}

void FTestCookHost::ShutdownShaderCompilers(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TConstArrayView<FString> MetadataDirectories)
{
}

void FTestCookHost::ProcessAsyncAssetTasks(TFunctionRef<void(UPackage*, bool)> PackageScope)
{
}

void FTestCookHost::TickCookObjects(float DeltaSeconds, bool bCookComplete)
{
}

bool FTestCookHost::IsMapClass(const UClass* Class) const
{
	return false;
}

void FTestCookHost::LoadMapListFromIni(const FString& Section, TArray<FString>& OutMaps)
{
}

UObject* FTestCookHost::FindMap(UPackage* Package)
{
	return nullptr;
}

void FTestCookHost::FixupLoadedMap(UObject* Map)
{
}

void FTestCookHost::CollectMapTilesToCook(UObject* Map, TArray<FString>& OutPackages)
{
}

bool FTestCookHost::BeginMapValidation(UObject* Map)
{
	return false;
}

void FTestCookHost::CheckMap(UObject* Map)
{
}

void FTestCookHost::EndMapValidation(UObject* Map)
{
}

bool FTestCookHost::BeginMapSaves(UObject* Map, bool& bOutForced)
{
	return false;
}

void FTestCookHost::EndMapSaves(UObject* Map, bool bForced)
{
}

FSavePackageResultStruct FTestCookHost::SavePackage(UPackage* Package, UObject* Asset, const TCHAR* Filename, const FSavePackageArgs& SaveArgs)
{
	return UPackage::Save(Package, Asset, Filename, SaveArgs);
}

UE::Tasks::TTask<FSavePackageResultStruct> FTestCookHost::SavePackageAsync(UPackage* Package, UObject* Asset, const TCHAR* Filename, const FSavePackageArgs& SaveArgs)
{
	return UE::Tasks::MakeCompletedTask<FSavePackageResultStruct>(SavePackage(Package, Asset, Filename, SaveArgs));
}

bool FTestCookHost::VerifyCanCookPackage(ICookInfo* CookInfo, FName PackageName, bool bLogError) const
{
	return true;
}

bool FTestCookHost::ShouldCookForPlatform(const UPackage* Package, const ITargetPlatform* TargetPlatform) const
{
	return true;
}

bool FTestCookHost::ShouldCookForPlatformBeforeLoad(FName PackageName, uint32 PackageFlags, const ITargetPlatform* TargetPlatform) const
{
	return true;
}

void FTestCookHost::ModifyCook(ICookInfo& CookInfo, TMap<FName, FPackageCookRule>& InOutRules)
{
}

void FTestCookHost::ModifyDLCCook(ICookInfo& CookInfo, TMap<FName, FPackageCookRule>& InOutRules)
{
}

void FTestCookHost::ModifyDLCBasePackages(const ITargetPlatform* TargetPlatform, TArray<FName>& InOutPackages, TSet<FName>& OutPackagesToClearResults) const
{
}

void FTestCookHost::ModifyCookReferences(FName PackageName, TArray<FName>& OutReferences)
{
}

bool FTestCookHost::HandleCookCommand(FStringView Token)
{
	return false;
}

bool FTestCookHost::BroadcastModifyCookDelegate(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TArray<FName>& InOutPackagesToCook, TArray<FName>& InOutPackagesToNeverCook)
{
	return false;
}

void FTestCookHost::AddBlueprintCompileDependencies(const UPackage* Package, TArray<FCookDependency>& OutDependencies)
{
}

bool FTestCookHost::FindProjectPackages(const FString& Wildcard, bool bMapsOnly, bool bNoDeveloperPackages, TArray<FString>& OutFilenames)
{
	return false;
}

const FString& FTestCookHost::GetCachedEditorThumbnailsFilename() const
{
	return ThumbnailsFilename;
}

void FTestCookHost::SaveEditorThumbnails(const FString& Filename, TArray<FAssetData>& Assets)
{
}

void FTestCookHost::ExecDeferredCommands()
{
}

void FTestCookHost::ExecConsoleCommand(const TCHAR* Command)
{
}

FString FTestCookHost::GetCookWorkerExecutablePath() const
{
	return FString();
}

bool FTestCookHost::WasLaunchedByEditor() const
{
	return false;
}

IAssetRegistryGeneratorHost& FTestCookHost::GetAssetRegistryGeneratorHost()
{
	return GeneratorHost;
}

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS
