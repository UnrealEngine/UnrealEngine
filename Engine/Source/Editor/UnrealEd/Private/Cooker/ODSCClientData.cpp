// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cooker/ODSCClientData.h"

#include "Async/TaskGraphInterfaces.h"
#include "Async/Async.h"
#include "HAL/FileManager.h"
#include "CoreGlobals.h"
#include "HAL/PlatformTime.h"
#include "Misc/DateTime.h"
#include "Misc/PackageName.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/AssetData.h"
#include "LandscapeMaterialInstanceConstant.h"
#include "MaterialShared.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "UObject/CoreRedirects.h"
#include "UObject/Linker.h"
#include "UObject/UObjectIterator.h"
#include "PackageTools.h"
#include "WorldPartition/WorldPartitionHelpers.h"
#include "WorldPartition/ContentBundle/ContentBundlePaths.h"


int32 GODSCShaderMapsLifetime = 25;
static FAutoConsoleVariableRef CVarODSCShaderMapsLifetime(
	TEXT("odsc.shadermaps.lifetime"),
	GODSCShaderMapsLifetime,
	TEXT("Controls how many shader recompiles can happen before deleting an unused shadermap. Higher values means more memory, but faster iteration time\n")
	TEXT("-1 means we never delete shader maps\n"),
	ECVF_Default);

int32 GODSCNumShaderMapsBeforeGC = 5000;
static FAutoConsoleVariableRef CVarODSCNumShaderMapsBeforeGC(
	TEXT("odsc.shadermaps.numbeforegc"),
	GODSCNumShaderMapsBeforeGC,
	TEXT("Controls how many shader maps we keep in memory before we start deleting them. Higher values means more memory, but faster iteration time\n")
	TEXT("-1 means we never delete shader maps\n"),
	ECVF_Default);

FString GODSCExludedClasses = "/Script/Engine.GameMode";
static FAutoConsoleVariableRef CVarODSCExludedClasses(
	TEXT("odsc.excludedclasses"),
	GODSCExludedClasses,
	TEXT("Controls what packages will be ignored during material loading to speed it up. This will exclude uassets inheriting from these classes\n")
	TEXT("This list can contain multiple classes, separated by '|'\n"),
	ECVF_Default);


namespace UE::Cook
{

class FODSCClientDataAccess
{
public:
	static FODSCClientData::FWorldPartitionAssets* TryFindInContentBundle(FSoftObjectPath& AssetSoftPath);
};

void FODSCClientData::OnClientConnected(const void* ConnectionPtr)
{
}

void FODSCClientData::OnClientDisconnected(const void* ConnectionPtr)
{
}

void FODSCClientData::PurgeMaterialShaderMaps(int32 Lifetime, int32 NumMapsToDelete, FODSCClientPersistentData::Value& MaterialShaderMapsKeptAlive)
{
	// Don't start counting shader lifetime until we go over the limit of shadermaps we want to keep in memory
	if (NumMapsToDelete <= 0)
	{
		return;
	}

	for (FODSCClientPersistentData::Value::TIterator Iter = MaterialShaderMapsKeptAlive.CreateIterator(); Iter; ++Iter)
	{
		int32& ShaderMapLifetime = Iter.Value();

		++ShaderMapLifetime;
		FMaterialShaderMap* MaterialShaderMap = Iter.Key();
		if ((Lifetime >= 0) && (ShaderMapLifetime > Lifetime) && (NumMapsToDelete > 0))
		{
			MaterialShaderMap->RemoveCompilingMaterialExternalDependency();
			Iter.RemoveCurrent();
			--NumMapsToDelete;
		}
	}
}

namespace ODSCPrivate
{
	template <typename AssetType>
	static void AddPackagesOfLoadedAssets(TSet<UPackage*>& InOutPackages)
	{
		for (TObjectIterator<AssetType> It; It; ++It)
		{
			UPackage* Package = It->GetPackage();
			if (!Package->HasAnyPackageFlags(PKG_CompiledIn) && Package != GetTransientPackage() && !Package->GetName().StartsWith(TEXT("/Temp/")))
			{
				InOutPackages.Add(Package);
			}
		}
	}

	/** The content packages a material's shaders are built from: materials, instances, functions and parameter collections. */
	static TArray<UPackage*> GatherLoadedMaterialPackages()
	{
		TSet<UPackage*> Packages;
		AddPackagesOfLoadedAssets<UMaterialInterface>(Packages);
		AddPackagesOfLoadedAssets<UMaterialFunctionInterface>(Packages);
		AddPackagesOfLoadedAssets<UMaterialParameterCollection>(Packages);
		return Packages.Array();
	}
}

void FODSCClientData::FlushClientPersistentData(const void* ConnectionPtr, const bool bInResetLoaders)
{
	FScopeLock PollablesScopeLock(&ODSCClientPersistentDataLock);
	int32 NumMapsToDelete = (GODSCNumShaderMapsBeforeGC >= 0) ? ODSCClientPersistentData.MaterialShaderMapsKeptAlive.Num() - GODSCNumShaderMapsBeforeGC : 0;
	PurgeMaterialShaderMaps(GODSCShaderMapsLifetime, NumMapsToDelete, ODSCClientPersistentData.MaterialShaderMapsKeptAlive);

	if (!bInResetLoaders)
	{
		return;
	}

	// The editor sends a reset before it saves, and a save fails while this server holds the file open.
	// Release the material files, they are reopened on demand.
	TArray<UObject*> MaterialPackages(ODSCPrivate::GatherLoadedMaterialPackages());
	ResetLoaders(MaterialPackages);
}

void FODSCClientData::KeepClientPersistentData(const void* ConnectionPtr, const TArray<TStrongObjectPtr<UMaterialInterface>>& LoadedMaterialsToRecompile)
{
	FScopeLock PollablesScopeLock(&ODSCClientPersistentDataLock);
	for (const TStrongObjectPtr<UMaterialInterface>& MaterialInterface : LoadedMaterialsToRecompile)
	{
		for (int32 QualityLevelIndex = 0; QualityLevelIndex <= EMaterialQualityLevel::Num; ++QualityLevelIndex)
		{
			for (int32 ShaderPlatformIndex = 0; ShaderPlatformIndex < EShaderPlatform::SP_NumPlatforms; ++ShaderPlatformIndex)
			{
				const FMaterialResource* MaterialResource = MaterialInterface->GetMaterialResource((EShaderPlatform)ShaderPlatformIndex, (EMaterialQualityLevel::Type)QualityLevelIndex);
				if (!MaterialResource)
				{
					continue;
				}
				FMaterialShaderMap* CompilingShaderMap = FMaterialShaderMap::FindCompilingShaderMap(MaterialResource->GetGameThreadCompilingShaderMapId());
				if (!CompilingShaderMap)
				{
					continue;
				}

				int32& Lifetime = ODSCClientPersistentData.MaterialShaderMapsKeptAlive.FindOrAdd(CompilingShaderMap, -1);
				// On first insertion, we add the external dependency, and set to 0 such that the call to PurgeMaterialShaderMaps will always work with positive value
				if (Lifetime == -1)
				{
					CompilingShaderMap->AddCompilingMaterialExternalDependency();
				}
				Lifetime = 0;
			}
		}

		CleanupWorldPartitionAssets();
	}
}

TMap<FString, FODSCClientData::FWorldPartitionAssets> FODSCClientData::WorldPartitionAssets;
TSet<FString> FODSCClientData::ScannedWorldPartitionPaths;
TSet<FName> FODSCClientData::ExcludedPackageNames;

void FODSCClientData::CleanupWorldPartitionAssets()
{
	TSet<UPackage*> PackagesToUnloadSet;
	for (auto Iter = WorldPartitionAssets.CreateIterator(); Iter; ++Iter)
	{
		FWorldPartitionAssets& DynamicMaterialData = Iter.Value();
		if (DynamicMaterialData.PackagePtr.IsValid())
		{
			PackagesToUnloadSet.FindOrAdd(DynamicMaterialData.PackagePtr.Get());
			DynamicMaterialData.PackagePtr = nullptr;
		}
	}

	TArray<UPackage*> PackagesToUnloadArray;
	for (UPackage* Package : PackagesToUnloadSet)
	{
		PackagesToUnloadArray.Add(Package);
	}

	FText OutErrorMessage;
	// bUnloadDirtyPackages=true because some systems (UPCGGraphInstance::RefreshParameters for example) mark the package dirty 
	// and prevent the unloading from happening
	UPackageTools::UnloadPackages(PackagesToUnloadArray, OutErrorMessage, true /*bUnloadDirtyPackages*/);

	if (!OutErrorMessage.IsEmpty())
	{
		UE_LOGF(LogShaders, Error, "UPackageTools::UnloadPackages: %ls", *OutErrorMessage.ToString());
	}
}

bool ExtractMaterialPath(FSoftObjectPath& MaterialPath, FSoftObjectPath& ActorPath, const FString& MaterialKey)
{
	FString MaterialPathString;
	FString ActorPathString;
	int32 ActorSeparatorIndex = MaterialKey.Find(":::");
	if (ActorSeparatorIndex != INDEX_NONE)
	{
		MaterialPathString = MaterialKey.Left(ActorSeparatorIndex);
		ActorPathString = MaterialKey.Right(MaterialKey.Len() - ActorSeparatorIndex - 3);
	}
	else
	{
		MaterialPathString = MaterialKey;
	}

	bool bValidActorPath = false;
	if (!ActorPathString.IsEmpty())
	{
		if (!FWorldPartitionHelpers::ConvertRuntimePathToEditorPath(ActorPathString, ActorPath))
		{
			ActorPathString.ReplaceInline(TEXT("/_Generated_/"), TEXT("/"));
			ActorPath = ActorPathString;
		}
		else
		{
			bValidActorPath = true;
		}
	}

	if (!FWorldPartitionHelpers::ConvertRuntimePathToEditorPath(MaterialPathString, MaterialPath))
	{
		MaterialPathString.ReplaceInline(TEXT("/_Generated_/"), TEXT("/"));
		MaterialPath = MaterialPathString;
		if (!bValidActorPath)
		{
			return false;
		}
	}
	return true;
}

void FODSCClientData::ReloadChangedPackages()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FODSCClientData::ReloadChangedPackages);

	const double ScanStartTime = FPlatformTime::Seconds();

	// Packages seen for the first time are compared against the process start, so an edit saved after the startup load
	// but before the first request still counts as changed. Filenames are resolved once, an empty one means no file.
	static const FDateTime ProcessStartTime = FDateTime::UtcNow() - FTimespan::FromSeconds(FPlatformTime::Seconds() - GStartTime);
	static TMap<FName, FDateTime> LastSeenFileTimes;
	static TMap<FName, FString> PackageFilenames;

	struct FChangedPackage
	{
		UPackage* Package;
		FName Name;
		FDateTime FileTime;
	};
	TArray<FChangedPackage> ChangedPackages;
	const TArray<UPackage*> MaterialPackages = ODSCPrivate::GatherLoadedMaterialPackages();
	for (UPackage* Package : MaterialPackages)
	{
		FString* Filename = PackageFilenames.Find(Package->GetFName());
		if (!Filename)
		{
			FString ResolvedFilename;
			FPackageName::DoesPackageExist(Package->GetName(), &ResolvedFilename);
			Filename = &PackageFilenames.Add(Package->GetFName(), MoveTemp(ResolvedFilename));
		}
		if (Filename->IsEmpty())
		{
			continue;
		}
		const FDateTime FileTime = IFileManager::Get().GetTimeStamp(**Filename);
		if (FileTime > LastSeenFileTimes.FindOrAdd(Package->GetFName(), ProcessStartTime))
		{
			ChangedPackages.Add({ Package, Package->GetFName(), FileTime });
		}
	}

	UE_LOGF(LogShaders, Verbose, "ODSC checked %d material packages for changes in %.1f ms", MaterialPackages.Num(), (FPlatformTime::Seconds() - ScanStartTime) * 1000.0);
	if (ChangedPackages.IsEmpty())
	{
		return;
	}

	TArray<UPackage*> PackagesToReload;
	for (FChangedPackage const& Changed : ChangedPackages)
	{
		PackagesToReload.Add(Changed.Package);
	}
	FText ErrorMessage;
	UPackageTools::ReloadPackages(PackagesToReload, ErrorMessage, EReloadPackagesInteractionMode::AssumePositive);

	// The return value only says whether any package reloaded, so each one is checked on its own. A reloaded package is
	// replaced under its name and the old object renamed away, a failed one is renamed back. Only a reloaded package's
	// timestamp is recorded, so a failure is retried on the next request instead of leaving the loaded copy stale.
	TArray<FString> ReloadedNames;
	TArray<FString> FailedNames;
	for (FChangedPackage const& Changed : ChangedPackages)
	{
		if (FindPackage(nullptr, *Changed.Name.ToString()) != Changed.Package)
		{
			LastSeenFileTimes.FindOrAdd(Changed.Name) = Changed.FileTime;
			ReloadedNames.Add(Changed.Name.ToString());
		}
		else
		{
			FailedNames.Add(Changed.Name.ToString());
		}
	}
	UE_CLOGF(!ReloadedNames.IsEmpty(), LogShaders, Display, "ODSC reloaded %d package(s) whose files changed since they were loaded: %ls",
		ReloadedNames.Num(), *FString::Join(ReloadedNames, TEXT(", ")));
	UE_CLOGF(!FailedNames.IsEmpty(), LogShaders, Warning, "ODSC could not reload %d changed package(s), retrying on the next request: %ls. %ls",
		FailedNames.Num(), *FString::Join(FailedNames, TEXT(", ")), *ErrorMessage.ToString());
}

UMaterialInterface* FODSCClientData::FindMaterial(const FString& InMaterialKey)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*FString::Printf(TEXT("FODSCClientData_FindMaterial %s"), *InMaterialKey));

	UE_CALL_ONCE([](){ SetupClassExclusionList(); });

	// Setup some packages exclusion as loading some packages may take a long time and are not necessary in the context of ODSC
	TArray<FCoreRedirect> CoreRedirectExcludedPackages; 
	FName InvalidPath(TEXT("/ODSC/Invalid/Path"));
	{
		CoreRedirectExcludedPackages.Reserve(ExcludedPackageNames.Num());
		for (FName ExcludedPackage : ExcludedPackageNames)
		{
			CoreRedirectExcludedPackages.Add(FCoreRedirect(ECoreRedirectFlags::Type_Package, ExcludedPackage.ToString(), InvalidPath.ToString()));
		}
	}

	FCoreRedirects::AddRedirectList(CoreRedirectExcludedPackages, InvalidPath.ToString());

	ON_SCOPE_EXIT
	{
		FCoreRedirects::RemoveRedirectList(CoreRedirectExcludedPackages, InvalidPath.ToString());
	};

	FSoftObjectPath MaterialPath;
	FSoftObjectPath ActorPath;
	bool bIsWorldPartitionPath = ExtractMaterialPath(MaterialPath, ActorPath, InMaterialKey);

	UMaterialInterface* MaterialInterface = nullptr;

	if (bIsWorldPartitionPath)
	{
		MaterialInterface = TryFindWorldPartitionMaterial(MaterialPath, ActorPath);
		if (MaterialInterface)
		{
			return MaterialInterface;
		}
	}

	MaterialInterface = FindObject<UMaterialInterface>(nullptr, *MaterialPath.ToString());
	if (MaterialInterface)
	{
		return MaterialInterface;
	}

	MaterialInterface = LoadObject<UMaterialInterface>(nullptr, *MaterialPath.ToString());	

	return MaterialInterface;
}

FSoftObjectPath GetWorldPartitionActorPath(const FSoftObjectPath& InMaterialSoftPath)
{
	FString PathToProxy = InMaterialSoftPath.ToString();
	// Remove the landscape prefix since Landscape MIC are embedded in the package of their proxy
	FString LandscapeMaterialInstanceConstantClassName = ULandscapeMaterialInstanceConstant::StaticClass()->GetFName().ToString();
	int32 SubObjectNameChopIndex = PathToProxy.Find(FString(".") + LandscapeMaterialInstanceConstantClassName, ESearchCase::IgnoreCase, ESearchDir::FromEnd);
	if (SubObjectNameChopIndex != INDEX_NONE)
	{
		PathToProxy.LeftChopInline(PathToProxy.Len() - SubObjectNameChopIndex);
		return FSoftObjectPath(PathToProxy);
	}

	return FSoftObjectPath();
}

FODSCClientData::FWorldPartitionAssets* FODSCClientDataAccess::TryFindInContentBundle(FSoftObjectPath& AssetSoftPath)
{
	TStringBuilder<256> ActualMountPointPackageName;
	TStringBuilder<256> ActualMountPointFilePath;
	TStringBuilder<256> ActualRelPath;

	FPackageName::TryGetMountPointForPath(AssetSoftPath.ToString(), ActualMountPointPackageName, ActualMountPointFilePath, ActualRelPath);

	FString ActualRelPathString(ActualRelPath);
	
	FODSCClientData::FWorldPartitionAssets* DynamicMaterialData = nullptr;
	// WP actors with a path like /MyMountPoint/CB/ have their paths actually remapped to /Game/
	if (ActualRelPathString.StartsWith(TEXT("CB/")))
	{
		FString ActualRelPathStringCopy(TEXT("/Game"));
		ActualRelPathStringCopy += ActualRelPathString.Right(ActualRelPathString.Len() - 2);
		DynamicMaterialData = FODSCClientData::WorldPartitionAssets.Find(ActualRelPathStringCopy);
		if (DynamicMaterialData)
		{
			AssetSoftPath.SetPath(ActualRelPathStringCopy);
		}
	}

	return DynamicMaterialData;
}


UMaterialInterface* FODSCClientData::TryFindWorldPartitionMaterial(const FSoftObjectPath& InMaterialSoftPath, const FSoftObjectPath& InActorSoftPath)
{
	FSoftObjectPath ActorSoftPath(InActorSoftPath);
	FSoftObjectPath MaterialSoftPath(InMaterialSoftPath);

	ScanWorldPartitionAssets(MaterialSoftPath.GetAssetPath().GetPackageName().ToString());
	ScanWorldPartitionAssets(ActorSoftPath.GetAssetPath().GetPackageName().ToString());

	FWorldPartitionAssets* DynamicMaterialData = WorldPartitionAssets.Find(*MaterialSoftPath.ToString());
	// Landscape sometimes issues requests without actors. Try to reconstruct the path 
	if (DynamicMaterialData == nullptr && !ActorSoftPath.IsValid())
	{
		ActorSoftPath = GetWorldPartitionActorPath(MaterialSoftPath);
	}

	if (DynamicMaterialData == nullptr && ActorSoftPath.IsValid())
	{
		DynamicMaterialData = WorldPartitionAssets.Find(ActorSoftPath.ToString());
	}

	if (DynamicMaterialData == nullptr && MaterialSoftPath.IsValid())
	{
		DynamicMaterialData = FODSCClientDataAccess::TryFindInContentBundle(MaterialSoftPath);
	}

	if (DynamicMaterialData == nullptr && ActorSoftPath.IsValid())
	{
		DynamicMaterialData = FODSCClientDataAccess::TryFindInContentBundle(ActorSoftPath);
	}

	if (DynamicMaterialData == nullptr)
	{
		return nullptr;
	}

	if (!DynamicMaterialData->PackagePtr)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*FString::Printf(TEXT("FODSCClientData_LoadPackage %s"), *DynamicMaterialData->PackageName));

		// Hosted in an editor, the package can be one the editor has open with unsaved edits, which the cleanup must not unload.
		const bool bOpenInEditor = GIsEditor && !IsRunningCommandlet() && FindPackage(nullptr, *DynamicMaterialData->PackageName) != nullptr;
		UPackage* const Package = LoadPackage(nullptr, *DynamicMaterialData->PackageName, LOAD_None);
		if (!bOpenInEditor)
		{
			DynamicMaterialData->PackagePtr = TStrongObjectPtr<UPackage>(Package);
		}
	}

	TArray<FString> MaterialPathsToTry;
	MaterialPathsToTry.Add(MaterialSoftPath.ToString());

	{
		// When the provided material path doesn't work, try to replace the base path by the package's
		FTopLevelAssetPath MaterialTopPath;
		MaterialTopPath.TrySetPath(FName(DynamicMaterialData->PackageName), MaterialSoftPath.GetAssetPath().GetAssetName());
		FSoftObjectPath MaterialSoftPathCopy(MaterialTopPath, MaterialSoftPath.GetSubPathString());
		MaterialPathsToTry.Add(MaterialSoftPathCopy.ToString());
	}

	UMaterialInterface* MaterialInterface = nullptr;
	for (const FString& MaterialPathToTry : MaterialPathsToTry)
	{
		MaterialInterface = FindObject<UMaterialInterface>(nullptr, *MaterialPathToTry);
		if (MaterialInterface)
		{
			return MaterialInterface;
		}
	}

	for (const FString& MaterialPathToTry : MaterialPathsToTry)
	{
		MaterialInterface = LoadObject<UMaterialInterface>(nullptr, *MaterialPathToTry);
		if (MaterialInterface)
		{
			return MaterialInterface;
		}
	}

	return MaterialInterface;

}

void FODSCClientData::ScanWorldPartitionAssets(const FString& InAssetPath)
{
	if (InAssetPath.IsEmpty())
	{
		return;
	}

	bool bAlreadySeenPath;
	ScannedWorldPartitionPaths.FindOrAdd(InAssetPath, &bAlreadySeenPath);
	if (bAlreadySeenPath)
	{
		return;
	}

	FString AssetPath = InAssetPath;

	TArray<FString> PathsToScan;
	PathsToScan.Add(AssetPath);
	PathsToScan.Append(ULevel::GetExternalObjectsPaths(AssetPath));

	{
		TStringBuilder<256> ActualMountPointPackageName;
		TStringBuilder<256> ActualMountPointFilePath;
		TStringBuilder<256> ActualRelPath;

		FPackageName::TryGetMountPointForPath(InAssetPath, ActualMountPointPackageName, ActualMountPointFilePath, ActualRelPath);

		// If we have /MyOtherMountPoint/CB/ as a base path, try scanning the external folders' content bundle as well
		FString ActualMountPointPackageNameString(ActualMountPointPackageName);
		if (!ActualMountPointPackageNameString.StartsWith(TEXT("/Game/")))
		{
			FString ActualRelPathStr(ActualRelPath);
			if (ActualRelPathStr.StartsWith(TEXT("CB/")))
			{
				PathsToScan.Add(ActualMountPointPackageNameString + FPackagePath::GetExternalActorsFolderName() + TEXT("/ContentBundle/"));
				PathsToScan.Add(ActualMountPointPackageNameString + FPackagePath::GetExternalObjectsFolderName() + TEXT("/ContentBundle/"));
			}
		}
	}


	// Do a synchronous scan of the level external actors path.					
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FODSCClientData_ScanSynchronous);
		AssetRegistry.ScanSynchronous(PathsToScan, TArray<FString>(), UE::AssetRegistry::EScanFlags::IgnoreInvalidPathWarning);
	}

	FARFilter Filter;
	Filter.bRecursivePaths = true;
	Filter.bIncludeOnlyOnDiskAssets = true;
	for (FString& PackagePath : PathsToScan)
	{
		Filter.PackagePaths.Add(*PackagePath);
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(GetAssets);
	TArray<FAssetData> Assets;
	AssetRegistry.GetAssets(Filter, Assets);

	for (FAssetData& AssetData : Assets)
	{
		FWorldPartitionAssets DynamicMaterialData{};
		DynamicMaterialData.PackageName = AssetData.PackageName.ToString();
		WorldPartitionAssets.Add(AssetData.GetSoftObjectPath().ToString(), DynamicMaterialData);

        // Uncomment to see all the WP actors collected
//		UE_LOGF(LogShaders, Display, "ScanAssets: %ls->%ls", *AssetData.GetSoftObjectPath().ToString(), *DynamicMaterialData.PackageName);

	}
}

static bool DetectIsUAssetByNames(FStringView PackageName, FStringView ObjectPathName)
{
	FStringView PackageBaseName;
	{
		// Get everything after the last slash
		int32 IndexOfLastSlash = INDEX_NONE;
		PackageName.FindLastChar(TEXT('/'), IndexOfLastSlash);
		PackageBaseName = PackageName.Mid(IndexOfLastSlash + 1);
	}

	return PackageBaseName.Equals(ObjectPathName, ESearchCase::IgnoreCase);
}

static void AddUClassPackagesToExclusionList(TSet<FName>& ExcludedPackageNames, const FString& ClassName)
{
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	FARFilter Filter;
	Filter.bRecursiveClasses = true;
	Filter.ClassPaths.Add(FTopLevelAssetPath(ClassName));
	TSet<FTopLevelAssetPath> DerivedClassNames;
	AssetRegistry.GetDerivedClassNames(Filter.ClassPaths, {}, DerivedClassNames);

	// Still keep script packages
	for (FTopLevelAssetPath& DerivedClassName : DerivedClassNames)
	{
		FString ObjectName = DerivedClassName.GetAssetName().ToString();
		// Remove suffix for compiled blueprint classes
		ObjectName.RemoveFromEnd(TEXT("_C"));
		
		bool bIsUAsset = DetectIsUAssetByNames(DerivedClassName.GetPackageName().ToString(), ObjectName);
		if (!bIsUAsset)
		{
			continue;
		}

		UE_LOGF(LogShaders, Display, "FODSCClientData excluding package '%ls' because '%ls' is a uasset inheriting from %ls", 
			   *DerivedClassName.GetPackageName().ToString(), *DerivedClassName.ToString(), *ClassName);

		ExcludedPackageNames.Add(FName(DerivedClassName.GetPackageName().ToString()));
	}
}

void FODSCClientData::SetupClassExclusionList()
{
	TArray<FString> ClassNames;
	
	GODSCExludedClasses.ParseIntoArray(ClassNames, TEXT("|"));
	for (FString& ClassName : ClassNames)
	{
		AddUClassPackagesToExclusionList(ExcludedPackageNames, ClassName);
	}
}

}
