// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GenerateNaniteDisplacedMeshCommandlet.h"

#include "Algo/AllOf.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "CollectionManagerModule.h"
#include "Dom/JsonObject.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "IAssetTools.h"
#include "ICollectionContainer.h"
#include "ICollectionManager.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/NamePermissionList.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "ModuleDescriptor.h"
#include "NaniteDisplacedMeshEditorModule.h"
#include "NaniteDisplacedMeshLog.h"
#include "PackageSourceControlHelper.h"
#include "PluginReferenceDescriptor.h"
#include "ProjectDescriptor.h"
#include "Settings/ProjectPackagingSettings.h"
#include "String/ParseTokens.h"
#include "UObject/GCObjectScopeGuard.h"
#include "UObject/LinkerLoad.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/ObjectResource.h"
#include "UObject/Package.h"
#include "UObject/UObjectThreadContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GenerateNaniteDisplacedMeshCommandlet)

namespace UE::NaniteDisplacedMesh::Private::GenerateNaniteDisplacedMesh
{
	bool IsEditorOnlyModule(const FModuleDescriptor& Module)
	{
		switch (Module.Type)
		{
		case EHostType::Editor:
		case EHostType::EditorNoCommandlet:
		case EHostType::EditorAndProgram:
		case EHostType::UncookedOnly:
			return true;
		default:
			break;
		}
		return Module.TargetAllowList.Num() > 0 && Algo::AllOf(Module.TargetAllowList, [](EBuildTargetType TargetType) { return TargetType == EBuildTargetType::Editor; });
	}

	// Mirrors UFortEditorValidatorSubsystem::GetAllEditorOnlyPlugins: a plugin is treated as
	// editor-only if (a) its .uplugin sets the non-canonical "EditorOnly": true field,
	// (b) every module it has is an editor-only module, or (c) the project's plugin reference
	// excludes both Client and Server build targets.
	TArray<FString> GatherEditorOnlyPluginMounts()
	{
		TArray<FString> Mounts;
	#if WITH_EDITOR
		TSet<FString> EditorOnlyPluginNames;

		for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetEnabledPlugins())
		{
			bool bEditorOnly = false;
			if (const TSharedPtr<FJsonObject>& DescriptorJson = Plugin->GetDescriptorJson())
			{
				DescriptorJson->TryGetBoolField(TEXT("EditorOnly"), bEditorOnly);
			}
			const TArray<FModuleDescriptor>& Modules = Plugin->GetDescriptor().Modules;
			if (bEditorOnly || (Modules.Num() > 0 && Algo::AllOf(Modules, &IsEditorOnlyModule)))
			{
				EditorOnlyPluginNames.Add(Plugin->GetName());
			}
		}

		if (const FProjectDescriptor* Project = IProjectManager::Get().GetCurrentProject())
		{
			for (const FPluginReferenceDescriptor& PluginRef : Project->Plugins)
			{
				if (!PluginRef.IsEnabledForTarget(EBuildTargetType::Client)
					&& !PluginRef.IsEnabledForTarget(EBuildTargetType::Server))
				{
					EditorOnlyPluginNames.Add(PluginRef.Name);
				}
			}
		}

		Mounts.Reserve(EditorOnlyPluginNames.Num());
		for (const FString& PluginName : EditorOnlyPluginNames)
		{
			if (TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName))
			{
				if (Plugin->CanContainContent())
				{
					// GetMountedAssetPath returns "/PluginName/"; strip trailing '/' for
					// directory-boundary matching against package names.
					FString Mount = Plugin->GetMountedAssetPath();
					while (Mount.EndsWith(TEXT("/")))
					{
						Mount.LeftChopInline(1, EAllowShrinking::No);
					}
					if (!Mount.IsEmpty())
					{
						Mounts.Add(MoveTemp(Mount));
					}
				}
			}
		}
	#endif
		return Mounts;
	}

	// Expands UProjectPackagingSettings::DirectoriesToNeverCook into long-package-name
	// prefixes ready for directory-boundary matching. Entries in that array are either a
	// full package path (/Game/Foo, /Engine/Foo, /PluginName/Foo) or a path relative to
	// /Game (Foo → /Game/Foo). See ProjectPackagingSettings.h for the documented convention.
	TArray<FString> GatherNeverCookPackagePathPrefixes()
	{
		TArray<FString> Prefixes;
		const UProjectPackagingSettings* PackagingSettings = GetDefault<UProjectPackagingSettings>();
		if (!PackagingSettings)
		{
			return Prefixes;
		}
		Prefixes.Reserve(PackagingSettings->DirectoriesToNeverCook.Num());
		for (const FDirectoryPath& Dir : PackagingSettings->DirectoriesToNeverCook)
		{
			if (Dir.Path.IsEmpty())
			{
				continue;
			}
			FString LongPackagePath = Dir.Path.StartsWith(TEXT("/"))
				? Dir.Path
				: FString(TEXT("/Game/")) + Dir.Path;
			while (LongPackagePath.EndsWith(TEXT("/")))
			{
				LongPackagePath.LeftChopInline(1, EAllowShrinking::No);
			}
			if (!LongPackagePath.IsEmpty())
			{
				Prefixes.Add(MoveTemp(LongPackagePath));
			}
		}
		return Prefixes;
	}

	// Directory-boundary StartsWith: matches only if PackagePath equals Prefix exactly
	// or is immediately followed by '/'. Prevents /Game/FooBar from matching /Game/Foo.
	bool PackagePathHasPrefix(const FString& PackagePath, const FString& Prefix)
	{
		if (PackagePath.Len() < Prefix.Len() || !PackagePath.StartsWith(Prefix, ESearchCase::IgnoreCase))
		{
			return false;
		}
		return PackagePath.Len() == Prefix.Len() || PackagePath[Prefix.Len()] == TEXT('/');
	}

	// Returns true when the package should be excluded from displaced-mesh scanning:
	//   - Path is under a DirectoriesToNeverCook entry  (project-configured, never cooked)
	//   - Path is under an editor-only plugin's mount   (plugin never cooked)
	bool ShouldSkipPackage(
		FName PackageName,
		const TArray<FString>& EditorOnlyPluginMounts,
		const TArray<FString>& NeverCookPackagePathPrefixes)
	{
		if (PackageName.IsNone())
		{
			return false;
		}
		const FString PackagePath = PackageName.ToString();
		for (const FString& Prefix : NeverCookPackagePathPrefixes)
		{
			if (PackagePathHasPrefix(PackagePath, Prefix))
			{
				return true;
			}
		}
		for (const FString& Mount : EditorOnlyPluginMounts)
		{
			if (PackagePathHasPrefix(PackagePath, Mount))
			{
				return true;
			}
		}
		return false;
	}

	// Returns whether the PackageName lives under one of PackageRoots.
	// @note	Walks the path to find the package root. The cost is that depth rather than the number of roots.
	//			There is one root for each external package folder per processed level.
	static bool IsPackageUnderAnyRoot(const FName PackageName, const TSet<FString>& PackageRoots)
	{
		if (PackageRoots.IsEmpty() || PackageName.IsNone())
		{
			return false;
		}

		FString BasePath = PackageName.ToString();
		int32 SlashIndex = INDEX_NONE;
		while (BasePath.FindLastChar(TEXT('/'), SlashIndex) && SlashIndex > 0)
		{
			BasePath.LeftInline(SlashIndex, EAllowShrinking::No);
			if (PackageRoots.Contains(BasePath))
			{
				return true;
			}
		}

		return false;
	}

	// Appends the roots of the external packages owned by the level being processed.
	// GetExternalObjectsPaths also returns the external actor paths, including the ones contributed by registered providers.
	// Content bundle and external data layer roots are therefore covered without special casing them.
	// @note	The content bundle provider enumerates in-memory GameFeatureData assets as well as on-disk ones.
	//			Roots still depend on which game feature plugins are loaded.
	static void AddOwnedExternalPackageRoots(const FName LevelPackageName, TSet<FString>& OutOwnedExternalPackageRoots)
	{
		for (FString& ExternalPath : ULevel::GetExternalObjectsPaths(LevelPackageName.ToString()))
		{
			while (ExternalPath.EndsWith(TEXT("/")))
			{
				ExternalPath.LeftChopInline(1, EAllowShrinking::No);
			}

			if (ExternalPath.IsEmpty())
			{
				continue;
			}

			// The registered providers contribute external actor roots only.
			// Add the external object path as well, so external objects can also be gathered.
			FString ExternalObjectsPath = ExternalPath.Replace(FPackagePath::GetExternalActorsFolderName(), FPackagePath::GetExternalObjectsFolderName());

			OutOwnedExternalPackageRoots.Add(MoveTemp(ExternalPath));
			OutOwnedExternalPackageRoots.Add(MoveTemp(ExternalObjectsPath));
		}
	}

	static TArray<FString> GetSortedArray(const TSet<FString>& PackageNames)
	{
		TArray<FString> SortedNames = PackageNames.Array();
		SortedNames.Sort();
		return SortedNames;
	}

	bool ShouldLoadLevel(const FAssetData& LevelAssetData, const TSet<FTopLevelAssetPath>& ImportToLookFor)
	{
		if (ImportToLookFor.IsEmpty())
		{
			return true;
		}

		if (ULevel::GetIsLevelUsingExternalActorsFromAsset(LevelAssetData))
		{
			return true;
		}

		/**
		 * Load_Verify tell the linker to not load the package but it will create the linker if the file exist and is valid.
		 * LOAD_NoVerify tell the linker to not check the import of the package (in the editor this will avoid loading the hard dependencies of the package)
		 * 
		 * This will create the package and allow us to check the import map without fully loading the level
		 */
		if (UPackage* Package = LoadPackage(nullptr, *LevelAssetData.PackageName.ToString(), LOAD_Verify | LOAD_NoVerify))
		{
			FLinkerLoad* LinkerLoad = Package->GetLinker();

			// Clear the load flags so that an load further down line won't be affected by the existing flags
			LinkerLoad->LoadFlags = LOAD_None;

			for (const FObjectImport& Dependency : LinkerLoad->ImportMap)
			{
				if (Dependency.OuterIndex.IsImport() && !Dependency.ObjectName.IsNone())
				{
					const FObjectImport& PackageDependency = LinkerLoad->ImportMap[Dependency.OuterIndex.ToImport()];
					if (PackageDependency.OuterIndex.IsNull())
					{
						FTopLevelAssetPath Import(PackageDependency.ObjectName, Dependency.ObjectName);

						// Low level optimization here. Only fully load the level if it import an class that might generate an displaced mesh.
						if (ImportToLookFor.Contains(Import))
						{
							return true;
						}
					}
				}
			}
		}

		return false;
	}
}


bool UGenerateNaniteDisplacedMeshCommandlet::IsRunning()
{
	static UClass* ThisCommandlet = StaticClass();
	static UClass* RunningCommandlet = GetRunningCommandletClass();
	return RunningCommandlet != nullptr && RunningCommandlet->IsChildOf(ThisCommandlet);
}

int32 UGenerateNaniteDisplacedMeshCommandlet::Main(const FString& CmdLineParams)
{
	const uint64 StartTime = FPlatformTime::Cycles64();
	bool bSuccess = true;

	WritableFoldersPermission = IAssetTools::Get().GetWritableFolderPermissionList();
	if (!WritableFoldersPermission->HasFiltering())
	{
		WritableFoldersPermission.Reset();
	}

	// Process the arguments
	TArray<FString> Tokens, Switches;
	TMap<FString, FString> Params;
	ParseCommandLine(*CmdLineParams, Tokens, Switches, Params);
	const FString CollectionFilter = Params.FindRef(TEXT("GNDMCollectionFilter"));
	const FString SubmitWithDescription = Params.FindRef(TEXT("GNDMSubmitWithDescription"));
	const FString ActorClassPathFilterString = Params.FindRef(TEXT("GNDMActorClassPathFilter"));
	const bool bDeleteUnused = Switches.Contains(TEXT("GNDMDeleteUnused"));
	const FString MapsPackageFilter = Params.FindRef(TEXT("Map"));
	bSaveModifiedActor = Switches.Contains(TEXT("GNDMSaveModifiedActors"));

	FPackageSourceControlHelper SourceControlHelper;
	UE_LOGF(LogNaniteDisplacedMesh, Display, "Revision control enabled: %ls", SourceControlHelper.UseSourceControl() ? TEXT("true") : TEXT("false"));

	FARFilter Filter;
	Filter.ClassPaths.Add(UWorld::StaticClass()->GetClassPathName());
	Filter.bIncludeOnlyOnDiskAssets = true;
	if (!CollectionFilter.IsEmpty())
	{
		UE_LOGF(LogNaniteDisplacedMesh, Display, "Use collection filter: %ls", *CollectionFilter);

		ICollectionManager& CollectionManager = FCollectionManagerModule::GetModule().Get();
		TSharedPtr<ICollectionContainer> CollectionContainer;
		FName CollectionName;
		ECollectionShareType::Type ShareType = ECollectionShareType::CST_All;
		if (CollectionManager.TryParseCollectionPath(CollectionFilter, &CollectionContainer, &CollectionName, &ShareType))
		{
			CollectionContainer->GetObjectsInCollection(CollectionName, ShareType, Filter.SoftObjectPaths, ECollectionRecursionFlags::SelfAndChildren);
		}
	}

	if (!MapsPackageFilter.IsEmpty())
	{
		TArray<FStringView> MapPackages;
		UE::String::ParseTokens(FStringView(MapsPackageFilter), TEXT('+'), MapPackages, UE::String::EParseTokensOptions::SkipEmpty | UE::String::EParseTokensOptions::Trim);

		Filter.PackageNames.Reserve(MapPackages.Num());
		for (const FStringView& MapPackage : MapPackages)
		{
			Filter.PackageNames.Add(FName(MapPackage));
		}
	}

	TArray<FTopLevelAssetPath> ClassesPathForActor;
	if (!ActorClassPathFilterString.IsEmpty())
	{
		UE_LOGF(LogNaniteDisplacedMesh, Display, "Use actor class path filter: %ls", *ActorClassPathFilterString);
		FStringView Argument = ActorClassPathFilterString;
		TArray<FStringView> ActorClassesString;
		UE::String::ParseTokens(Argument, TEXT(","), ActorClassesString, UE::String::EParseTokensOptions::SkipEmpty | UE::String::EParseTokensOptions::Trim);

		ClassesPathForActor.Reserve(ActorClassesString.Num());
		for (const FStringView& ClassString : ActorClassesString)
		{
			ClassesPathForActor.Emplace(ClassString);
		}
	}

	// Loading the memory settings from the cook
	int32 ValueInMB;
	if (GConfig->GetInt(TEXT("CookSettings"), TEXT("MemoryMinFreeVirtual"), ValueInMB, GEditorIni))
	{
		ValueInMB = FMath::Max(ValueInMB, 0);
		MemoryMinFreeVirtual = ValueInMB * 1024ULL * 1024ULL;
		UE_LOGF(LogNaniteDisplacedMesh, Display, "Loaded MemoryMinFreeVirtual from CookSettings (%d MiB)", ValueInMB);
	}

	if (GConfig->GetInt(TEXT("CookSettings"), TEXT("MemoryMaxUsedVirtual"), ValueInMB, GEditorIni))
	{
		ValueInMB = FMath::Max(ValueInMB, 0);
		MemoryMaxUsedVirtual = ValueInMB * 1024ULL * 1024ULL;
		UE_LOGF(LogNaniteDisplacedMesh, Display, "Loaded MemoryMaxUsedVirtual from CookSettings (%d MiB)", ValueInMB);
	}

	if (GConfig->GetInt(TEXT("CookSettings"), TEXT("MemoryMinFreePhysical"), ValueInMB, GEditorIni))
	{
		ValueInMB = FMath::Max(ValueInMB, 0);
		MemoryMinFreePhysical = ValueInMB * 1024ULL * 1024ULL;
		UE_LOGF(LogNaniteDisplacedMesh, Display, "Loaded MemoryMinFreePhysical from CookSettings (%d MiB)", ValueInMB);
	}

	if (GConfig->GetInt(TEXT("CookSettings"), TEXT("MemoryMaxUsedPhysical"), ValueInMB, GEditorIni))
	{
		ValueInMB = FMath::Max(ValueInMB, 0);
		MemoryMaxUsedPhysical = ValueInMB * 1024ULL * 1024ULL;
		UE_LOGF(LogNaniteDisplacedMesh, Display, "Loaded MemoryMaxUsedPhysical from CookSettings (%d MiB)", ValueInMB);
	}

	IAssetRegistry& AssetRegistry = FAssetRegistryModule::GetRegistry();

	// Force the full scan has some recent change have broken the dependency graph if the class of the asset being scanned isn't know yet know by the asset registry
	//if (UE::AssetRegistry::ShouldSearchAllAssetsAtStart())
	//{
	//	UE_LOGF(LogNaniteDisplacedMesh, Display, "Searching the levels that need to be processed and their dependencies (this may take a while)...");
	//}
	//else
	//{
	UE_LOGF(LogNaniteDisplacedMesh, Display, "Searching all assets (this may take a while)...");
	// This is automatically called in the regular editor but not always when running a commandlet
	// Must also search synchronously because AssetRegistry.IsLoadingAssets() won't account for this search
	AssetRegistry.SearchAllAssets(true);
	//}

	// Make sure the level are loaded in the asset registry
	for (const FSoftObjectPath& SoftObjectPaths : Filter.SoftObjectPaths)
	{
		AssetRegistry.WaitForPackage(SoftObjectPaths.GetLongPackageName());
	}

	TArray<FAssetData> LevelAssets;
	AssetRegistry.GetAssets(Filter, LevelAssets);

	// Filter out content that can never be part of a cook: editor-only plugin mounts and
	// project-configured DirectoriesToNeverCook entries.
	const TArray<FString> EditorOnlyPluginMounts = UE::NaniteDisplacedMesh::Private::GenerateNaniteDisplacedMesh::GatherEditorOnlyPluginMounts();
	const TArray<FString> NeverCookPackagePathPrefixes = UE::NaniteDisplacedMesh::Private::GenerateNaniteDisplacedMesh::GatherNeverCookPackagePathPrefixes();
	if (EditorOnlyPluginMounts.Num() > 0)
	{
		UE_LOGF(LogNaniteDisplacedMesh, Display, "Excluding content from %d editor-only plugin(s):\n\t%ls", EditorOnlyPluginMounts.Num(), *FString::Join(EditorOnlyPluginMounts, TEXT("\n\t")));
	}
	if (NeverCookPackagePathPrefixes.Num() > 0)
	{
		UE_LOGF(LogNaniteDisplacedMesh, Display, "Excluding content from %d DirectoriesToNeverCook entry(ies):\n\t%ls", NeverCookPackagePathPrefixes.Num(), *FString::Join(NeverCookPackagePathPrefixes, TEXT("\n\t")));
	}
	{
		const int32 PreFilterCount = LevelAssets.Num();
		LevelAssets.RemoveAll([&EditorOnlyPluginMounts, &NeverCookPackagePathPrefixes](const FAssetData& LevelAsset)
		{
			if (UE::NaniteDisplacedMesh::Private::GenerateNaniteDisplacedMesh::ShouldSkipPackage(LevelAsset.PackageName, EditorOnlyPluginMounts, NeverCookPackagePathPrefixes))
			{
				UE_LOGF(LogNaniteDisplacedMesh, Verbose, "Skipping editor-only/NeverCook level: %ls", *LevelAsset.PackageName.ToString());
				return true;
			}
			return false;
		});
		if (const int32 RemovedCount = PreFilterCount - LevelAssets.Num(); RemovedCount > 0)
		{
			UE_LOGF(LogNaniteDisplacedMesh, Display, "Excluded %d editor-only/NeverCook level(s) from the primary scan list", RemovedCount);
		}
	}

	// Add dependencies of the levels to the list of items that need to be processed even if they are not in the original request list.
	TArray<FAssetData> LevelAssetsAddedByDependencies;
	{
		TSet<FName> StopSearchAt;
		StopSearchAt.Reserve(LevelAssets.Num());
		for (const FAssetData& LevelAsset : LevelAssets)
		{
			StopSearchAt.Add(LevelAsset.PackageName);
		}

		TSet<FName> DependenciesToProcess;
		TArray<FName> CurrentDependencies;
		UE::AssetRegistry::FDependencyQuery QueryFlags;
		QueryFlags.Required = UE::AssetRegistry::EDependencyProperty::Game | UE::AssetRegistry::EDependencyProperty::Build;
		for (const FAssetData& LevelAsset : LevelAssets)
		{
			// Get the dependencies of the level recursively
			AssetRegistry.GetDependencies(LevelAsset.PackageName, CurrentDependencies, UE::AssetRegistry::EDependencyCategory::Package, QueryFlags);
			while (!CurrentDependencies.IsEmpty())
			{
				FName DependendPackageName = CurrentDependencies.Pop(EAllowShrinking::No);
				if (!StopSearchAt.Contains(DependendPackageName))
				{
					StopSearchAt.Add(DependendPackageName);
					// Cut the dep walk at editor-only plugin / NeverCook boundaries — those
					// assets can't be part of a cook so there's no point recursing through them.
					if (UE::NaniteDisplacedMesh::Private::GenerateNaniteDisplacedMesh::ShouldSkipPackage(DependendPackageName, EditorOnlyPluginMounts, NeverCookPackagePathPrefixes))
					{
						UE_LOGF(LogNaniteDisplacedMesh, Verbose, "Skipping editor-only/NeverCook dependency: %ls", *DependendPackageName.ToString());
						continue;
					}
					DependenciesToProcess.Add(DependendPackageName);
					AssetRegistry.WaitForPackage(DependendPackageName.ToString());
					AssetRegistry.GetDependencies(DependendPackageName, CurrentDependencies, UE::AssetRegistry::EDependencyCategory::Package, QueryFlags);
				}
			}
		}

		UE_LOGF(LogNaniteDisplacedMesh, Display, "Initial dependency pass found %d package(s) to process", DependenciesToProcess.Num());

		// Make a second pass for dependencies of packages being processed or external packages owned by a level being processed.
		// Content bundles and external data layers create level instance dependencies that the asset registry does not record.
		{
			AssetRegistry.WaitForCompletion();
			FARFilter WorldFilter;
			WorldFilter.ClassPaths.Add(UWorld::StaticClass()->GetClassPathName());
			WorldFilter.bIncludeOnlyOnDiskAssets = true;
			TArray<FAssetData> AllLevels;
			AssetRegistry.GetAssets(WorldFilter, AllLevels);
			
			TSet<FName> LevelsName;
			LevelsName.Reserve(AllLevels.Num());
			for (const FAssetData& LevelAsset : AllLevels)
			{
				LevelsName.Add(LevelAsset.PackageName);
			}

			// Build the candidate list first. Some steps may be skipped when nothing needs to be evaluated.
			// Gathering the external package roots below queries every GameFeatureData asset once per level.
			TArray<FName> CandidateLevels;
			CandidateLevels.Reserve(AllLevels.Num());
			for (const FAssetData& LevelAsset : AllLevels)
			{
				// StopSearchAt is the visited set, so it also holds dependencies that ShouldSkipPackage rejected.
				using UE::NaniteDisplacedMesh::Private::GenerateNaniteDisplacedMesh::ShouldSkipPackage;
				if (!StopSearchAt.Contains(LevelAsset.PackageName) && !ShouldSkipPackage(LevelAsset.PackageName, EditorOnlyPluginMounts, NeverCookPackagePathPrefixes))
				{
					CandidateLevels.Add(LevelAsset.PackageName);
				}
			}
			CandidateLevels.Sort([](const FName A, const FName B) { return A.Compare(B) < 0; });
			const int32 CandidateCount = CandidateLevels.Num();

			// Gather the root package paths for owned external packages ...
			TSet<FString> OwnedExternalPackageRoots;

			// Packages that will actually be processed.
			TSet<FName> ProcessedPackages;
			ProcessedPackages.Reserve(LevelAssets.Num() + DependenciesToProcess.Num());
			for (const FAssetData& LevelAsset : LevelAssets)
			{
				ProcessedPackages.Add(LevelAsset.PackageName);
			}
			ProcessedPackages.Append(DependenciesToProcess);

			// Build the list of roots from levels being processed. Content that does not cook should not pull other levels into the run.
			if (!CandidateLevels.IsEmpty())
			{
				for (const FName& PackageName : ProcessedPackages)
				{
					if (LevelsName.Contains(PackageName))
					{
						using UE::NaniteDisplacedMesh::Private::GenerateNaniteDisplacedMesh::AddOwnedExternalPackageRoots;
						AddOwnedExternalPackageRoots(PackageName, OwnedExternalPackageRoots);
					}
				}
			}

			{
				int32 PassCount = 0;
				int32 TotalAdditionalLevels = 0;
				TArray<FName> AddedLevels;
				TArray<FName> LevelReferencers;
				TSet<FName> UnreferencedLevels;

				bool bAddedAnyThisPass = true;
				while (bAddedAnyThisPass)
				{
					++PassCount;
					AddedLevels.Reset();
					UnreferencedLevels.Reset();

					for (const FName& CandidateLevel : CandidateLevels)
					{
						// This query must NOT filter by Game or Build like the initial dependencies pass.
						// PackageDependencyData clears the Game property on the edge from an external actor to its own world.
						LevelReferencers.Reset();
						AssetRegistry.GetReferencers(CandidateLevel, LevelReferencers, UE::AssetRegistry::EDependencyCategory::Package);
						if (LevelReferencers.IsEmpty())
						{
							UnreferencedLevels.Add(CandidateLevel);
							continue;
						}

						for (const FName& LevelReference : LevelReferencers)
						{
							// Add the candidate when the referencer is being processed, or is an external package owned by a level being processed.
							// The asset registry does handle such cases, and may not find these dependencies .
							using UE::NaniteDisplacedMesh::Private::GenerateNaniteDisplacedMesh::IsPackageUnderAnyRoot;
							if (ProcessedPackages.Contains(LevelReference) || IsPackageUnderAnyRoot(LevelReference, OwnedExternalPackageRoots))
							{
								AddedLevels.Add(CandidateLevel);
								break;
							}
						}
					}

					bAddedAnyThisPass = !AddedLevels.IsEmpty();
					if (bAddedAnyThisPass)
					{
						for (const FName& AddedLevel : AddedLevels)
						{
							DependenciesToProcess.Add(AddedLevel);
							ProcessedPackages.Add(AddedLevel);

							using UE::NaniteDisplacedMesh::Private::GenerateNaniteDisplacedMesh::AddOwnedExternalPackageRoots;
							AddOwnedExternalPackageRoots(AddedLevel, OwnedExternalPackageRoots);
						}
						TotalAdditionalLevels += AddedLevels.Num();

						// Drop levels added this pass along with the ones nothing references.
						// A candidate with no referencers can never be added by a later pass.
						const TSet<FName> AddedThisPass(AddedLevels);
						CandidateLevels.RemoveAll([&AddedThisPass, &UnreferencedLevels](const FName& CandidateLevel)
						{
							return AddedThisPass.Contains(CandidateLevel) || UnreferencedLevels.Contains(CandidateLevel);
						});
					}
				}

				UE_LOGF(LogNaniteDisplacedMesh, Display, "External package scan added %d of %d candidate level(s) in %d pass(es), from %d owned external package root(s)",
															TotalAdditionalLevels, CandidateCount, PassCount, OwnedExternalPackageRoots.Num());
			}
		}

		FARFilter DependenciesFilter;
		DependenciesFilter.ClassPaths.Add(UWorld::StaticClass()->GetClassPathName());
		DependenciesFilter.bIncludeOnlyOnDiskAssets = true;
		DependenciesFilter.PackageNames = DependenciesToProcess.Array();
		AssetRegistry.GetAssets(DependenciesFilter, LevelAssetsAddedByDependencies);
	}

	// Process the levels in a stable order so two runs can be diffed directly.
	// Asset registry enumeration order is not guaranteed consistent between processes.
	{
		constexpr auto ByPackageName = [](const FAssetData& A, const FAssetData& B) { return A.PackageName.Compare(B.PackageName) < 0; };
		LevelAssets.Sort(ByPackageName);
		LevelAssetsAddedByDependencies.Sort(ByPackageName);
	}

	// Prepare the actor filters for the level that use world partition or one file per actor
	{
		FARFilter ActorsARFilter;
		ActorsARFilter.ClassPaths = MoveTemp(ClassesPathForActor);
		ActorsARFilter.bRecursiveClasses = true;
		ActorsARFilter.bIncludeOnlyOnDiskAssets = true;
		AssetRegistry.CompileFilter(ActorsARFilter, PreCompiledActorsFilter);

		// The class filtering doesn't handle the redirector for the blueprints properly so we add them there
		// Not need to wait for the load of everything in the asset registry as the loading of the dependencies chain should include everything we need
		TArray<FAssetData> Redirectors;
		AssetRegistry.GetAssetsByClass(UObjectRedirector::StaticClass()->GetClassPathName(), Redirectors);
		for (const FAssetData& Redirector : Redirectors)
		{
			FSoftObjectPath RedirectedPath = AssetRegistry.GetRedirectedObjectPath(Redirector.GetSoftObjectPath());
			FTopLevelAssetPath RedirectedPathAsTopLevelAsset(RedirectedPath.GetAssetPath());
			if (PreCompiledActorsFilter.ClassPaths.Contains(RedirectedPathAsTopLevelAsset))
			{
				PreCompiledActorsFilter.ClassPaths.Add(FTopLevelAssetPath(Redirector.PackageName, Redirector.AssetName));
			}
		}
	}

	FNaniteDisplacedMeshEditorModule& Module = FNaniteDisplacedMeshEditorModule::GetModule();
	Module.OverrideNaniteDisplacedMeshLink.BindUObject(this, &UGenerateNaniteDisplacedMeshCommandlet::OnLinkDisplacedMesh);

	const int32 LevelCount = LevelAssets.Num() + LevelAssetsAddedByDependencies.Num();
	UE_LOGF(LogNaniteDisplacedMesh, Display, "Processing %d level(s)...", LevelCount);

	UE_LOGF(LogNaniteDisplacedMesh, Display, "Processing %d level(s) from the original query...", LevelAssets.Num());
	uint32 LevelIndex = 0;
	for (const FAssetData& LevelAsset : LevelAssets)
	{
		++LevelIndex;
		UE_LOGF(LogNaniteDisplacedMesh, Display, "-------------------------------------------------------------------");
		UE_LOGF(LogNaniteDisplacedMesh, Display, "Process Level: %ls (%d/%d)", *LevelAsset.GetSoftObjectPath().ToString(), LevelIndex, LevelCount);
		LoadLevel(LevelAsset);
	}

	UE_LOGF(LogNaniteDisplacedMesh, Display, "Processing the %d dependencies of the level(s) ...", LevelAssetsAddedByDependencies.Num());

	for (const FAssetData& LevelAsset : LevelAssetsAddedByDependencies)
	{
		++LevelIndex;
		UE_LOGF(LogNaniteDisplacedMesh, Display, "-------------------------------------------------------------------");
		UE_LOGF(LogNaniteDisplacedMesh, Display, "Process Level: %ls (%d/%d)", *LevelAsset.GetSoftObjectPath().ToString(), LevelIndex, LevelCount);
		UE_LOGF(LogNaniteDisplacedMesh, Display, "This level was added because it's a dependency of one of the processed level(s)");
		LoadLevel(LevelAsset);
	}

	Module.OverrideNaniteDisplacedMeshLink.Unbind();

	UE_LOGF(LogNaniteDisplacedMesh, Display, "======================= All levels processed ======================");
	UE_LOGF(LogNaniteDisplacedMesh, Display, "Linked %d unique mesh(es)", LinkedPackageNames.Num());

	UE_LOGF(LogNaniteDisplacedMesh, Display, "-------------------------------------------------------------------");

	if (LinkedPackageFolders.Num() > 0)
	{
		// Report every list in a stable order so two runs can be diffed, the deletion list above all.
		using UE::NaniteDisplacedMesh::Private::GenerateNaniteDisplacedMesh::GetSortedArray;

		UE_LOGF(LogNaniteDisplacedMesh, Display, "Find existing meshes (with prefix %ls) in %d folder(s):\n\t%ls",
				LinkedDisplacedMeshAssetNamePrefix, LinkedPackageFolders.Num(), *FString::Join(GetSortedArray(LinkedPackageFolders), TEXT("\n\t")));

		const TSet<FString> ExistingPackageNames  = GetPackagesInFolders(LinkedPackageFolders, LinkedDisplacedMeshAssetNamePrefix);
		const TSet<FString> UnusedPackageNames = ExistingPackageNames.Difference(LinkedPackageNames);

		UE_LOGF(LogNaniteDisplacedMesh, Display, "-------------------------------------------------------------------");

		if (ExistingPackageNames.Num() > 0)
		{
			UE_LOGF(LogNaniteDisplacedMesh, Display, "Found %d existing mesh(es):\n\t%ls", ExistingPackageNames.Num(), *FString::Join(GetSortedArray(ExistingPackageNames), TEXT("\n\t")));
		}
		else
		{
			UE_LOGF(LogNaniteDisplacedMesh, Display, "No existing meshes found");
		}

		UE_LOGF(LogNaniteDisplacedMesh, Display, "-------------------------------------------------------------------");


		TArray<FString> AddedPackageNamesAsArray = GetSortedArray(AddedPackageNames);
		if (AddedPackageNames.Num() > 0)
		{
			// Might be redundant, but not sure if we can rely on the auto check out on save
			SourceControlHelper.AddToSourceControl(AddedPackageNamesAsArray);
			UE_LOGF(LogNaniteDisplacedMesh, Display, "Found %d added mesh(es):\n\t%ls", AddedPackageNames.Num(), *FString::Join(AddedPackageNamesAsArray, TEXT("\n\t")));
		}
		else
		{
			UE_LOGF(LogNaniteDisplacedMesh, Display, "No added meshes found");
		}

		TArray<FString> OtherAddedPackagesAsArray = GetSortedArray(AddedOtherPackages);
		if (OtherAddedPackagesAsArray.Num())
		{
			// Might be redundant, but not sure if we can rely on the auto check out on save
			SourceControlHelper.AddToSourceControl(OtherAddedPackagesAsArray);
			UE_LOGF(LogNaniteDisplacedMesh, Display, "Modified %d Actor(s) or Level(s):\n\t%ls", OtherAddedPackagesAsArray.Num(), *FString::Join(OtherAddedPackagesAsArray, TEXT("\n\t")));
		}

		UE_LOGF(LogNaniteDisplacedMesh, Display, "-------------------------------------------------------------------");

		const TArray<FString> SortedUnusedPackageNames = GetSortedArray(UnusedPackageNames);
		if (UnusedPackageNames.Num() > 0)
		{
			UE_LOGF(LogNaniteDisplacedMesh, Display, "Found %d unused mesh(es):\n\t%ls", UnusedPackageNames.Num(), *FString::Join(SortedUnusedPackageNames, TEXT("\n\t")));
		}
		else
		{
			UE_LOGF(LogNaniteDisplacedMesh, Display, "No unused meshes found");
		}

		UE_LOGF(LogNaniteDisplacedMesh, Display, "-------------------------------------------------------------------");

		TArray<FString> DeletedFilenames;	
		if (bDeleteUnused)
		{
			const TArray<FString>& PackagesToDelete = SortedUnusedPackageNames;
			DeletedFilenames.Append(SourceControlHelpers::PackageFilenames(PackagesToDelete));

			if (PackagesToDelete.Num() > 0)
			{
				UE_LOGF(LogNaniteDisplacedMesh, Display, "Deleting %d unused mesh(es)...", PackagesToDelete.Num());
				if (!SourceControlHelper.Delete(PackagesToDelete))
				{
					UE_LOGF(LogNaniteDisplacedMesh, Error, "Failed to delete unused meshes!");
					bSuccess = false;
				}
			}
			else
			{
				UE_LOGF(LogNaniteDisplacedMesh, Display, "No unused meshes to delete");
			}

			UE_LOGF(LogNaniteDisplacedMesh, Display, "-------------------------------------------------------------------");
		}

		if (bSuccess && !SubmitWithDescription.IsEmpty())
		{
			UE_LOGF(LogNaniteDisplacedMesh, Display, "Use submit description: %ls", *SubmitWithDescription);

			TArray<FString> SubmitFilenames = SourceControlHelpers::PackageFilenames(AddedPackageNamesAsArray);
			SubmitFilenames.Append(DeletedFilenames);

			if (SubmitFilenames.Num() > 0)
			{
				UE_LOGF(LogNaniteDisplacedMesh, Display, "Submitting %d changed mesh(es)...", SubmitFilenames.Num());
				if (!SourceControlHelpers::CheckInFiles(SubmitFilenames, SubmitWithDescription))
				{
					UE_LOGF(LogNaniteDisplacedMesh, Error, "Failed to submit changed meshes!");
					bSuccess = false;
				}
			}
			else
			{
				UE_LOGF(LogNaniteDisplacedMesh, Display, "No changed meshes to submit");
			}

			UE_LOGF(LogNaniteDisplacedMesh, Display, "-------------------------------------------------------------------");
		}
	}
	else
	{
		UE_LOGF(LogNaniteDisplacedMesh, Display, "No meshes linked in processed levels");
	}

	CollectGarbage(RF_NoFlags);

	const FPlatformMemoryStats MemoryStats = FPlatformMemory::GetStats();
	UE_LOGF(LogNaniteDisplacedMesh, Display, "Peak virtual memory usage: %" UINT64_FMT " MiB", MemoryStats.PeakUsedVirtual / (1024 * 1024));
	UE_LOGF(LogNaniteDisplacedMesh, Display, "Peak physical memory usage: %" UINT64_FMT " MiB", MemoryStats.PeakUsedPhysical / (1024 * 1024));

	const uint64 EndTime = FPlatformTime::Cycles64();
	const int64 DurationInSeconds = FMath::CeilToInt(FPlatformTime::ToSeconds64(EndTime - StartTime));
	UE_LOGF(LogNaniteDisplacedMesh, Display, "Commandlet duration: %" INT64_FMT " second(s)", DurationInSeconds);

	return bSuccess ? 0 : 1;
}

UNaniteDisplacedMesh* UGenerateNaniteDisplacedMeshCommandlet::OnLinkDisplacedMesh(UNaniteDisplacedMesh* ExistingDisplacedMesh, FValidatedNaniteDisplacedMeshParams&& InParameters, const FNaniteDisplacedMeshLinkParameters& InLinkParameters)
{
	FNaniteDisplacedMeshEditorModule& Module = FNaniteDisplacedMeshEditorModule::GetModule();
	Module.OverrideNaniteDisplacedMeshLink.Unbind();

	bool bCreatedNewAsset = false;
	FNaniteDisplacedMeshLinkParameters ModifiedLinkParameter = InLinkParameters;
	ModifiedLinkParameter.bOutCreatedNewMesh = &bCreatedNewAsset;
	ModifiedLinkParameter.LinkDisplacedMeshAssetSetting = ELinkDisplacedMeshAssetSetting::LinkAgainstPersistentAsset;
	UNaniteDisplacedMesh* NaniteDisplacedMesh = LinkDisplacedMeshAsset(ExistingDisplacedMesh, MoveTemp(InParameters), ModifiedLinkParameter);
	if (InLinkParameters.bOutCreatedNewMesh)
	{
		*InLinkParameters.bOutCreatedNewMesh = bCreatedNewAsset;
	}

	if (NaniteDisplacedMesh != nullptr)
	{
		const FString PackageName = NaniteDisplacedMesh->GetPackage()->GetPathName();
		UE_LOGF(LogNaniteDisplacedMesh, Display, "Linked mesh: %ls", *PackageName);

		LinkedPackageNames.Add(PackageName);
		LinkedPackageFolders.Emplace(InLinkParameters.DisplacedMeshFolder);

		if (bCreatedNewAsset)
		{
			AddedPackageNames.Add(PackageName);
			PackagesToSave.Add(NaniteDisplacedMesh->GetPackage());
		}
	}

	Module.OverrideNaniteDisplacedMeshLink.BindUObject(this, &UGenerateNaniteDisplacedMeshCommandlet::OnLinkDisplacedMesh);
	return NaniteDisplacedMesh;
}

void UGenerateNaniteDisplacedMeshCommandlet::LoadLevel(const FAssetData& AssetData)
{
	if (AssetData.GetClass() != UWorld::StaticClass())
	{
		return;
	}

	if (!UE::NaniteDisplacedMesh::Private::GenerateNaniteDisplacedMesh::ShouldLoadLevel(AssetData, PreCompiledActorsFilter.ClassPaths))
	{
		return;
	}

	TSet<FName> LoadTags;
	// Tell the level to don't the external objects (has we will load those that interest us manually)
	LoadTags.Add(ULevel::DontLoadExternalObjectsTag);

	// Finish loading the potentially partially loaded package
	FLinkerInstancingContext InstancingContext(MoveTemp(LoadTags));
	LoadPackage(nullptr, *AssetData.PackageName.ToString(), LOAD_None, nullptr, &InstancingContext);
	
	// Get the world
	UWorld* World = Cast<UWorld>(AssetData.GetAsset(LoadTags));
	if (World == nullptr)
	{
		return;
	}

	World->AddToRoot();

	// Load the external actors (we should look with the open world team to see if there is a better way to do this)
	if (const ULevel* PersistentLevel = World->PersistentLevel)
	{
		if (PersistentLevel->bUseExternalActors)
		{
			IAssetRegistry& AssetRegistry = FAssetRegistryModule::GetRegistry();

			// No need to scan the folder since those are already scanned when we scanned the level dependencies

			FARFilter ActorsPathFilter;
			ActorsPathFilter.bRecursivePaths = true;
			ActorsPathFilter.bIncludeOnlyOnDiskAssets = true;

			// Content bundles and external data layers host their actors outside the base folder of the level.
			// Take every path the registered providers contribute rather than the base one alone.
			// A displaced material reached only by an external actor is otherwise never linked.
			const TArray<FString> ExternalActorsPaths = ULevel::GetExternalActorsPaths(AssetData.PackageName.ToString());
			ActorsPathFilter.PackagePaths.Reserve(ExternalActorsPaths.Num());
			for (const FString& ExternalActorsPath : ExternalActorsPaths)
			{
				ActorsPathFilter.PackagePaths.Add(FName(*ExternalActorsPath));
			}

			FARCompiledFilter CompiledActorsPathFilter;
			AssetRegistry.CompileFilter(ActorsPathFilter, CompiledActorsPathFilter);

			PreCompiledActorsFilter.PackagePaths = MoveTemp(CompiledActorsPathFilter.PackagePaths);
			AssetRegistry.EnumerateAssets(PreCompiledActorsFilter, [this](const FAssetData& AssetData)
				{
					// This will load the actor and the commandlet will capture the emitted linking events.
					UObject* Asset = AssetData.GetAsset();

					if (bSaveModifiedActor && Asset)
					{
						UPackage* AssetPackage = Asset->GetPackage();
						if (AssetPackage && AssetPackage->IsDirty())
						{
							PackagesToSave.Add(AssetPackage);
							AddedOtherPackages.Add(AssetPackage->GetPathName());
						}
					}

					FreeMemoryIfNeeded();
					return true;
				});
		}
		else
		{
			if (bSaveModifiedActor)
			{
				if (UPackage* LevelPackage = PersistentLevel->GetPackage())
				{
					if (LevelPackage->IsDirty())
					{
						PackagesToSave.Add(LevelPackage);
						AddedOtherPackages.Add(LevelPackage->GetPathName());
					}
				}
			}

			FreeMemoryIfNeeded();
		}
	}

	SavePackages();
	World->RemoveFromRoot();
}

void UGenerateNaniteDisplacedMeshCommandlet::SavePackages()
{
	TArray<UPackage*> PackagesToSaveAsArray = PackagesToSave.Array();
	PackagesToSave.Reset();
	UEditorLoadingAndSavingUtils::SavePackages(PackagesToSaveAsArray, /*bOnlyDirty=*/ false);
}

void UGenerateNaniteDisplacedMeshCommandlet::FreeMemoryIfNeeded()
{
	if (ShouldFreeMemory())
	{
		// Save package that need to be saved. Some then might be collected by the garbage collector
		SavePackages();
		CollectGarbage(RF_NoFlags);
	}
}

bool UGenerateNaniteDisplacedMeshCommandlet::ShouldFreeMemory() const
{
	const FPlatformMemoryStats MemoryStats = FPlatformMemory::GetStats();
	if (MemoryMinFreeVirtual > 0 && MemoryStats.AvailableVirtual < MemoryMinFreeVirtual)
	{
		UE_LOGF(LogNaniteDisplacedMesh, Display, "Low virtual memory available (%lld MiB). kicking GC.", MemoryStats.AvailableVirtual / 1024 / 1024);
		return true;
	}

	if (MemoryMinFreePhysical > 0 && MemoryStats.AvailablePhysical < MemoryMinFreePhysical)
	{
		UE_LOGF(LogNaniteDisplacedMesh, Display, "Low physical memory available (%lld MiB). kicking GC.", MemoryStats.AvailablePhysical / 1024 / 1024);
		return true;
	}

	if (MemoryMaxUsedVirtual > 0 && MemoryStats.UsedVirtual > MemoryMaxUsedVirtual)
	{
		UE_LOGF(LogNaniteDisplacedMesh, Display, "High virtual memory usage (%lld MiB). kicking GC.", MemoryStats.UsedVirtual / 1024 / 1024);
		return true;
	}

	if (MemoryMaxUsedPhysical > 0 && MemoryStats.UsedPhysical > MemoryMaxUsedPhysical)
	{
		UE_LOGF(LogNaniteDisplacedMesh, Display, "High physical memory usage (%lld MiB). kicking GC.", MemoryStats.UsedPhysical / 1024 / 1024);
		return true;
	}

	return false;
}

TSet<FString> UGenerateNaniteDisplacedMeshCommandlet::GetPackagesInFolders(const TSet<FString>& Folders, const FString& NamePrefix)
{
	TSet<FString> PackageNames;
	const IAssetRegistry& AssetRegistry = FAssetRegistryModule::GetRegistry();

	for (const FString& Folder : Folders)
	{
		TArray<FAssetData> Assets;
		AssetRegistry.GetAssetsByPath(*Folder, Assets, true, true);

		const FString PackageNamePrefix = Folder / NamePrefix;
		for (const FAssetData& Asset : Assets)
		{
			const FString PackageName = Asset.PackageName.ToString();
			if (PackageName.StartsWith(PackageNamePrefix)) PackageNames.Add(PackageName);
		}
	}

	return MoveTemp(PackageNames);
}

namespace UE::GenerateNaniteDisplacedMesh::Private
{
	void RunCommandlet(const TArray<FString>& Args)
	{
		TArray<FString> CmdLineArgs;
		if (Args.IsValidIndex(0)) CmdLineArgs.Add(FString::Printf(TEXT("-GNDMCollectionFilter=\"%s\""), *Args[0]));
		if (Args.IsValidIndex(1) && Args[1].Equals(TEXT("true"), ESearchCase::IgnoreCase)) CmdLineArgs.Add(TEXT("-GNDMDeleteUnused"));
		if (Args.IsValidIndex(2)) CmdLineArgs.Add(FString::Printf(TEXT("-GNDMSubmitWithDescription=\"%s\""), *Args[2]));
		const FString CmdLineParams = FString::Join(CmdLineArgs, TEXT(" "));

		UE_LOGF(LogNaniteDisplacedMesh, Display, "Run commandlet GenerateNaniteDisplacedMesh: %ls", *CmdLineParams);

		UGenerateNaniteDisplacedMeshCommandlet* Commandlet = NewObject<UGenerateNaniteDisplacedMeshCommandlet>();
		FGCObjectScopeGuard ScopeGuard(Commandlet);
		Commandlet->Main(CmdLineParams);
	}

	static FAutoConsoleCommand ConsoleCommand = FAutoConsoleCommand(
		TEXT("GenerateNaniteDisplacedMesh"),
		TEXT("Generate nanite displacement mesh assets"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RunCommandlet)
		);
}

