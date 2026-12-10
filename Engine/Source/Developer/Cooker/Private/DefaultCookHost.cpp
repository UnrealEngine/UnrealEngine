// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cooker/DefaultCookHost.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Tasks/Task.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace UE::Cook
{

void FDefaultAssetRegistryGeneratorHost::UpdateManagementDatabase(ICookInfo& CookInfo)
{
}

bool FDefaultAssetRegistryGeneratorHost::GetPackageChunkIds(FName PackageName, const ITargetPlatform* TargetPlatform, TConstArrayView<int32> ExistingChunkIds, TArray<int32>& OutChunkIds)
{
	OutChunkIds.Append(ExistingChunkIds);
	return true;
}

void FDefaultAssetRegistryGeneratorHost::UpdateCachedChunkMapAfterCook(const TSet<FName>& CookedPackages, const TSet<FName>& StartupPackages)
{
}

void FDefaultAssetRegistryGeneratorHost::GetPakChunkIdToStringMapping(TMap<int32, FString>& OutMapping)
{
}

FName FDefaultAssetRegistryGeneratorHost::GetUniqueAssetRegistryName(int32 ChunkId) const
{
	return NAME_None;
}

void FDefaultAssetRegistryGeneratorHost::SetAssignLayerChunk(FAssignLayerChunk* Assign)
{
	AssignLayer = Assign;
}

void FDefaultAssetRegistryGeneratorHost::AssignLayerChunk(const TMap<FName, FString>* ChunkManifest, const FString& Platform, int32 ChunkIndex, int32& OutChunkLayer)
{
	if (AssignLayer)
	{
		AssignLayer(ChunkManifest, Platform, ChunkIndex, OutChunkLayer);
	}
}

FName FDefaultAssetRegistryGeneratorHost::GetEncryptionKeyAssetTagName() const
{
	return NAME_None;
}

FGuid FDefaultAssetRegistryGeneratorHost::GetChunkEncryptionKeyGuid(int32 ChunkId) const
{
	return FGuid();
}

TSet<int32> FDefaultAssetRegistryGeneratorHost::GetEncryptedChunkIDsForPackage(FName PackageName) const
{
	return {};
}

int32 FDefaultAssetRegistryGeneratorHost::GetContentEncryptionGroupChunkID(FName GroupName) const
{
	return INDEX_NONE;
}

void FDefaultAssetRegistryGeneratorHost::EnumerateContentEncryptionGroups(TFunctionRef<void(FName GroupName, const TSet<FName>& PackageNames, const TSet<FString>& NonAssetFiles)> Visitor)
{
}

void FDefaultAssetRegistryGeneratorHost::GetCollectionNames(TArray<FName>& OutNames) const
{
}

void FDefaultAssetRegistryGeneratorHost::GetAssetsInCollection(FName CollectionName, TArray<FSoftObjectPath>& OutAssets) const
{
}

void FDefaultAssetRegistryGeneratorHost::PreSaveAssetRegistry(const ITargetPlatform* TargetPlatform, const TSet<FName>& CookedPackages)
{
}

void FDefaultAssetRegistryGeneratorHost::PostSaveAssetRegistry()
{
}

void FDefaultCookHost::ProcessAsyncAssetTasks(TFunctionRef<void(UPackage*, bool)> PackageScope)
{
}

void FDefaultCookHost::TickCookObjects(float DeltaSeconds, bool bCookComplete)
{
}

bool FDefaultCookHost::IsMapClass(const UClass* Class) const
{
	return false;
}

void FDefaultCookHost::LoadMapListFromIni(const FString& Section, TArray<FString>& OutMaps)
{
}

UObject* FDefaultCookHost::FindMap(UPackage* Package)
{
	return nullptr;
}

void FDefaultCookHost::FixupLoadedMap(UObject* Map)
{
}

void FDefaultCookHost::CollectMapTilesToCook(UObject* Map, TArray<FString>& OutPackages)
{
}

bool FDefaultCookHost::BeginMapValidation(UObject* Map)
{
	return false;
}

void FDefaultCookHost::CheckMap(UObject* Map)
{
}

void FDefaultCookHost::EndMapValidation(UObject* Map)
{
}

bool FDefaultCookHost::BeginMapSaves(UObject* Map, bool& bOutForced)
{
	return false;
}

void FDefaultCookHost::EndMapSaves(UObject* Map, bool bForced)
{
}

FSavePackageResultStruct FDefaultCookHost::SavePackage(UPackage* Package, UObject* Asset, const TCHAR* Filename, const FSavePackageArgs& SaveArgs)
{
	return UPackage::Save(Package, Asset, Filename, SaveArgs);
}

UE::Tasks::TTask<FSavePackageResultStruct> FDefaultCookHost::SavePackageAsync(UPackage* Package, UObject* Asset, const TCHAR* Filename, const FSavePackageArgs& SaveArgs)
{
	return UPackage::SaveAsync(Package, Asset, Filename, SaveArgs);
}

bool FDefaultCookHost::VerifyCanCookPackage(ICookInfo* CookInfo, FName PackageName, bool bLogError) const
{
	return true;
}

bool FDefaultCookHost::ShouldCookForPlatform(const UPackage* Package, const ITargetPlatform* TargetPlatform) const
{
	return true;
}

bool FDefaultCookHost::ShouldCookForPlatformBeforeLoad(FName PackageName, uint32 PackageFlags, const ITargetPlatform* TargetPlatform) const
{
	return true;
}

void FDefaultCookHost::ModifyCook(ICookInfo& CookInfo, TMap<FName, FPackageCookRule>& InOutRules)
{
}

void FDefaultCookHost::ModifyDLCCook(ICookInfo& CookInfo, TMap<FName, FPackageCookRule>& InOutRules)
{
}

void FDefaultCookHost::ModifyDLCBasePackages(const ITargetPlatform* TargetPlatform, TArray<FName>& InOutPackages, TSet<FName>& OutPackagesToClearResults) const
{
}

void FDefaultCookHost::ModifyCookReferences(FName PackageName, TArray<FName>& OutReferences)
{
}

bool FDefaultCookHost::HandleCookCommand(FStringView Token)
{
	return false;
}

bool FDefaultCookHost::BroadcastModifyCookDelegate(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TArray<FName>& InOutPackagesToCook, TArray<FName>& InOutPackagesToNeverCook)
{
	return false;
}

void FDefaultCookHost::AddBlueprintCompileDependencies(const UPackage* Package, TArray<FCookDependency>& OutDependencies)
{
}

void FDefaultCookHost::GetGameDefaultObjects(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TMap<FName, TArray<FName>>& OutGameDefaultObjects) const
{
}

void FDefaultCookHost::GetInputPackages(TArray<FString>& OutPackages) const
{
}

// The packages of every mounted content root outside the engine, without localized variants.
bool FDefaultCookHost::FindProjectPackages(const FString& Wildcard, bool bMapsOnly, bool bNoDeveloperPackages, TArray<FString>& OutFilenames)
{
	if (bMapsOnly && FPaths::GetExtension(Wildcard, true) != FPackageName::GetMapPackageExtension())
	{
		return false;
	}

	const int32 NumBefore = OutFilenames.Num();
	const FString EngineDir = FPaths::ConvertRelativePathToFull(FPaths::EngineDir());
	TArray<FString> RootPaths;
	FPackageName::QueryRootContentPaths(RootPaths);
	for (const FString& RootPath : RootPaths)
	{
		FString RootDir;
		if (!FPackageName::TryConvertLongPackageNameToFilename(RootPath, RootDir))
		{
			continue;
		}
		RootDir = FPaths::ConvertRelativePathToFull(RootDir);
		RootDir.RemoveFromEnd(TEXT("/"));
		if (FPaths::IsUnderDirectory(RootDir, EngineDir))
		{
			continue;
		}

		TArray<FString> Filenames;
		IFileManager::Get().FindFilesRecursive(Filenames, *RootDir, *Wildcard, true, false);
		for (FString& Filename : Filenames)
		{
			const FStringView RelativePath = FStringView(Filename).RightChop(RootDir.Len());
			if (RelativePath.Contains(TEXTVIEW("/L10N/")) || (bNoDeveloperPackages && RelativePath.Contains(TEXTVIEW("/Developers/"))))
			{
				continue;
			}
			OutFilenames.Add(MoveTemp(Filename));
		}
	}
	return OutFilenames.Num() > NumBefore;
}

const FString& FDefaultCookHost::GetCachedEditorThumbnailsFilename() const
{
	return ThumbnailsFilename;
}

void FDefaultCookHost::SaveEditorThumbnails(const FString& Filename, TArray<FAssetData>& Assets)
{
}

void FDefaultCookHost::ExecDeferredCommands()
{
}

void FDefaultCookHost::ExecConsoleCommand(const TCHAR* Command)
{
}

FString FDefaultCookHost::GetCookWorkerExecutablePath() const
{
	return FPlatformProcess::ExecutablePath();
}

bool FDefaultCookHost::WasLaunchedByEditor() const
{
	return false;
}

IAssetRegistryGeneratorHost& FDefaultCookHost::GetAssetRegistryGeneratorHost()
{
	return GeneratorHost;
}

} // namespace UE::Cook
