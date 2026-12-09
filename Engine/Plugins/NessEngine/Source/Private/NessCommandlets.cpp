// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NessCommandlets.h"
#include "NessEngineLog.h"
#include "NessRoundtripTest.h"
#include "NessTestAssets.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/World.h"
#include "HAL/PlatformFileManager.h"
#include "Interfaces/IPluginManager.h"
#include "IPlatformFileSandboxWrapper.h"
#include "Logging/StructuredLog.h"
#include "Misc/AsciiSet.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CoreMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/PackageReload.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"
#include "StateTreeInstanceData.h"

#if WITH_EDITOR
#include "AssetCompilingManager.h"
#include "Engine/AssetManager.h"
#include "Engine/Blueprint.h"
#include "Kismet2/KismetEditorUtilities.h"
#endif

namespace Ness::UE { struct FDiffObjectContext; }

static bool DiffStateTreeInstanceData(const void* A, const void* B, const FStructProperty*, Ness::UE::FDiffObjectContext& Ctx)
{
	if (A == B)
	{
		return false;
	}

	if (!A || !B)
	{
		return true;
	}

	return Ness::UE::DiffStructs(
		&static_cast<const FStateTreeInstanceData*>(A)->GetStorage(),
		&static_cast<const FStateTreeInstanceData*>(B)->GetStorage(),
		FStateTreeInstanceStorage::StaticStruct(), Ctx);
}

// Temporary maintained filter to ignore diffs reported by RoundtripViaLinkerBatch
// that currently relies on IsIdentical property comparisons of loaded objects.
// This will be replaced with a more robust and scalable approach that also captures custom bound data.
static const Ness::UE::FLinkerDiffSettings& GetLinkerDiffSettings()
{
	static Ness::UE::FLinkerDiffSettings Settings
	{
		.BypassNativeIdenticalStructs
		{
			"AnimNextVariableReference",			// FAnimNextVariableReference::Identical compares Object pointer
			"BindableObject",						// FBindableObject::Identical (generated) compares ConstantValue object pointer
			"FontData",								// Native FFontData::operator== with object pointers
			"GameplayEffectVersion",				// FGameplayEffectVersion::Identical is hardcoded to return false
			"NiagaraMeshMaterialOverride",			// Native FNiagaraMeshMaterialOverride::operator== with object pointers
			"PoseSearchDatabaseAnimationAsset",		// Native operator== compares AnimAsset object pointer
			"SoundAttenuationSettings",				// FSoundAttenuationSettings::Identical compares PluginSettings object pointers via a property
													// walk in UE::Audio::Private::AreSavedPropertiesIdentical
			
		},
		.IgnoreStructs
		{
			"KeyHandleMap",						// Transient FIndexedCurve handle cache, only serialized when transacting and regenerated lazily on access
			"NiagaraCompileHash",				// FNiagaraCompileHash has just a single uint64 Hash property
			"RigVMByteCode",					// URigVM::ByteCodeStorage; custom-serialized non-deterministic byte code
		},
		.IgnorePropertiesForStructs
		{
			TPair<FName, FName>("LayerUsageDebugColor",				"LandscapeLayerInfoObject"			),
			TPair<FName, FName>("ParameterStateId",					"MaterialInstanceConstant"			),
			TPair<FName, FName>("LightingGuid",						"MaterialInterface"					),
			TPair<FName, FName>("Version",							"NiagaraDataChannelVariable"		),
			TPair<FName, FName>("ExposedVersion",					"NiagaraEmitter"					),
			TPair<FName, FName>("ChangeId",							"NiagaraGraph"						),
			TPair<FName, FName>("LastBuiltTraversalDataChangeId",	"NiagaraGraph"						),
			TPair<FName, FName>("BaseId",							"NiagaraGraphScriptUsageInfo"		),
			TPair<FName, FName>("ChangeId",							"NiagaraNode"						),
			TPair<FName, FName>("PinOutputToPinDefaultPersistentId","NiagaraNodeParameterMapGet"		),
			TPair<FName, FName>("UniqueId",							"NiagaraParameterDefinitionsBase"	),
			TPair<FName, FName>("ChangeId",							"NiagaraScriptVariable"				),
			TPair<FName, FName>("VariableGuid",						"NiagaraVariableMetaData"			),
		},
		.IgnorePropertiesForBases
		{
			{"GraphGuid",	"EdGraph"},
			{"NodeGuid",	"EdGraphNode"},
		},
		.DiffFunctions
		{
			{ FStateTreeInstanceData::StaticStruct(), &DiffStateTreeInstanceData },
		}
	};
	return Settings;
}

static void FlushAsyncOperations(const TCHAR* Context)
{
	UE_LOGFMT(LogNessEngine, Display, "FlushAsyncOperations : {Context} ...", Context);
	
	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(Context);
	FlushAsyncLoading();
	(*GFlushStreamingFunc)();
#if WITH_EDITOR
	FAssetCompilingManager::Get().FinishAllCompilation();
#endif
}

static void LoadObjectsString(TArray<UObject*>& Out, FStringView AssetString)
{
	while (!AssetString.IsEmpty())
	{
		int32 CommaIdx;
		bool bHasMore = AssetString.FindChar(',', CommaIdx);
		FStringView PathStr = bHasMore ? AssetString.Left(CommaIdx) : AssetString;
		AssetString.RightChopInline(bHasMore ? CommaIdx + 1 : AssetString.Len());

		if (!PathStr.IsEmpty())
		{
			FSoftObjectPath AssetPath(PathStr);
			UObject* Object = AssetPath.TryLoad();
			checkf(Object, TEXT("Failed to load %s (%s)"), *AssetPath.ToString(), *FString(PathStr));
			Out.Add(Object);
		}
	}
}

static void LoadObjectsFile(TArray<UObject*>& Out, FStringView FileString)
{
	FString FilePath(FileString.RightChop(5));
	FString AssetString;
	if (FFileHelper::LoadFileToString(AssetString, *FilePath))
	{
		AssetString.ReplaceInline(TEXT("\r\n"), TEXT(","), ESearchCase::CaseSensitive);
		AssetString.ReplaceInline(TEXT("\n"), TEXT(","), ESearchCase::CaseSensitive);
		LoadObjectsString(Out, AssetString);
	}
	else
	{
		checkf(false, TEXT("Failed to read assets file '%s'"), *FilePath);
	}
}

static void LoadObjectsTest(TArray<UObject*>& Out)
{
	using namespace Ness::UE;
	Out.Append(CreateTestAssets());
}

static TArray<FAssetData> GatherAssets(bool bMapsOnly, TConstArrayView<FString> MountPathsFilter)
{
	UE_LOGFMT(LogNessEngine, Display, "Loading asset registry...");

	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(AssetRegistryConstants::ModuleName);

	TArray<FAssetData> Assets;

	if (!MountPathsFilter.IsEmpty())
	{
		// The asset registry wants "/Root" package paths, not "/Root/" mount points
		TArray<FString> PackagePaths;
		FARFilter Filter;
		for (const FString& MountPath : MountPathsFilter)
		{
			FString PackagePath = MountPath.LeftChop(1);
			Filter.PackagePaths.Add(FName(PackagePath));
			PackagePaths.Add(MoveTemp(PackagePath));
		}
		const FString PackagePathsString = FString::Join(PackagePaths, TEXT(","));
		UE_LOGFMT(LogNessEngine, Display, "Scanning {Paths}...", PackagePathsString);
		AssetRegistryModule.Get().ScanPathsSynchronous(PackagePaths);

		Filter.bRecursivePaths = true;
		Filter.bIncludeOnlyOnDiskAssets = true;
		if (bMapsOnly)
		{
			Filter.ClassPaths.Add(FTopLevelAssetPath("/Script/Engine", "World"));
			Filter.bRecursiveClasses = true;
		}
		AssetRegistryModule.Get().GetAssets(Filter, Assets);
		UE_LOGFMT(LogNessEngine, Display, "Loading {Num} {Kind} in {Paths}...", Assets.Num(), bMapsOnly ? TEXT("maps") : TEXT("assets"), PackagePathsString);
	}
	else
	{
		AssetRegistryModule.Get().SearchAllAssets(true);

		if (bMapsOnly)
		{
			// find all .umaps in asset registry
			UE_LOGFMT(LogNessEngine, Display, "Gathering all maps...");
			AssetRegistryModule.Get().GetAssetsByClass(FTopLevelAssetPath("/Script/Engine", "World"), /* out */ Assets, true);
			UE_LOGFMT(LogNessEngine, Display, "Loading all {Assets} maps...", Assets.Num());
		}
		else
		{
			// find all .uassets and .umaps in asset registry
			UE_LOGFMT(LogNessEngine, Display, "Gathering all assets...");
			AssetRegistryModule.Get().GetAllAssets(Assets, true);
			UE_LOGFMT(LogNessEngine, Display, "Loading all {Assets} assets...", Assets.Num());
		}
	}

	return Assets;
}

static void LoadObjectsAll(TArray<UObject*>& Out, bool bMapsOnly=false, TConstArrayView<FString> MountPathsFilter = {})
{
	TArray<FAssetData> Assets = GatherAssets(bMapsOnly, MountPathsFilter);

	for (FAssetData& Map : Assets)
	{
		FSoftObjectPath AssetPath = Map.GetSoftObjectPath();
		AssetPath.LoadAsync({});
	}

	// Dependencies might have been loaded so make sure we process only filtered mount paths by building an explicit Package list
	if (!MountPathsFilter.IsEmpty())
	{
		FlushAsyncOperations(TEXT("MountPathsFilterFlush"));

		ForEachObjectOfClass(UPackage::StaticClass(), [&Out, MountPathsFilter](UObject* Package)
		{
			const FString PackageName = Package->GetName();
			for (const FString& MountPath : MountPathsFilter)
			{
				if (PackageName.StartsWith(MountPath))
				{
					Out.Add(Package);
					break;
				}
			}
		}, /*bIncludeDerivedClasses*/ false);
		checkf(!Out.IsEmpty(), TEXT("No packages loaded from the mount paths filter"));
		UE_LOGFMT(LogNessEngine, Display, "Gathered {Num} packages in the mount paths filter", Out.Num());
	}
}

// Transitively adds the mount points of Plugin's dependencies on published UEFN modules, which are plugins named by their module guid
static void AddGuidPluginDependencies(const IPlugin& Plugin, TArray<FString>& MountPathsFilter, TSet<FString>& VisitedPlugins)
{
	for (const FPluginReferenceDescriptor& Dependency : Plugin.GetDescriptor().Plugins)
	{
		// todo: Only the lowercase hyphenated format Fortnite uses for published module plugin names is recognized for now
		if (FGuid Guid; !Dependency.bEnabled || !FGuid::ParseExact(Dependency.Name, EGuidFormats::DigitsWithHyphensLower, Guid))
		{
			continue;
		}

		bool bAlreadyVisited = false;
		VisitedPlugins.Add(Dependency.Name, &bAlreadyVisited);
		if (bAlreadyVisited)
		{
			continue;
		}

		TSharedPtr<IPlugin> DependencyPlugin = IPluginManager::Get().FindPlugin(Dependency.Name);
		if (!DependencyPlugin || !DependencyPlugin->IsEnabled())
		{
			UE_LOGFMT(LogNessEngine, Warning, "Skipping dependency {Dependency} of {Plugin}, plugin is {Reason}", Dependency.Name, Plugin.GetName(), DependencyPlugin ? TEXT("not enabled") : TEXT("not found"));
			continue;
		}

		FString MountPath = FString::Printf(TEXT("/%s/"), *Dependency.Name);
		if (FPackageName::MountPointExists(MountPath))
		{
			UE_LOGFMT(LogNessEngine, Display, "Restricting assets to {MountPath} (dependency of {Plugin})", MountPath, Plugin.GetName());
			MountPathsFilter.Add(MoveTemp(MountPath));
		}
		else
		{
			UE_LOGFMT(LogNessEngine, Warning, "Skipping dependency {Dependency} of {Plugin}, its content is not mounted at {MountPath}", Dependency.Name, Plugin.GetName(), MountPath);
		}

		AddGuidPluginDependencies(*DependencyPlugin, MountPathsFilter, VisitedPlugins);
	}
}

static TArray<FString> ParseMountPathsFilter(FStringView Params)
{
	TArray<FString> MountPathsFilter;

	constexpr FStringView DLCNameSwitch = TEXTVIEW("-dlcname=");
	if (int32 Index = Params.Find(DLCNameSwitch); Index != INDEX_NONE)
	{
		const TCHAR* It = Params.GetData() + Index + DLCNameSwitch.Len();
		const FStringView DLCName(It, FAsciiSet::FindFirstOrEnd(It, FAsciiSet(" ")) - It);

		FString MountPath = FString::Printf(TEXT("/%.*s/"), DLCName.Len(), DLCName.GetData());
		if (FPackageName::MountPointExists(MountPath))
		{
			UE_LOGFMT(LogNessEngine, Display, "Restricting assets to {MountPath}", MountPath);
		}
		else
		{
			UE_LOGFMT(LogNessEngine, Error, "-dlcname={DLCName} content is not mounted at {MountPath}, no assets will be loaded", DLCName, MountPath);
		}
		MountPathsFilter.Add(MoveTemp(MountPath));

		if (TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(DLCName))
		{
			TSet<FString> VisitedPlugins = { FString(DLCName) };
			AddGuidPluginDependencies(*Plugin, MountPathsFilter, VisitedPlugins);
		}
		else
		{
			UE_LOGFMT(LogNessEngine, Warning, "-dlcname={DLCName} plugin not found, skipping its dependencies", DLCName);
		}
	}

	return MountPathsFilter;
}

static TArray<UObject*> LoadObjects(FStringView Params)
{
	TArray<UObject*> Objects;

	// E.g.
	// -assets=/BRRoot/BRRoot.BRRoot,/Game/Maps/FrontEnd
	// -assets=maps
	// -assets=all
	// -assets=all -dlcname=MyPlugin

	const TArray<FString> MountPathsFilter = ParseMountPathsFilter(Params);

	if (int32 Index = Params.Find(TEXT("-load=")); Index != INDEX_NONE)
	{
		check(!TEXT("'-load=...' is now '-assets=...'"));
		return Objects;
	}

	constexpr FStringView AssetsSwitch = TEXTVIEW("-assets=");
	if (int32 Index = Params.Find(AssetsSwitch); Index == INDEX_NONE)
	{
		return Objects;
	}
	else
	{
		Params.RightChopInline(Index + AssetsSwitch.Len());
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(LoadAssets);

	const TCHAR* It = Params.GetData();
	FStringView AssetString(It, FAsciiSet::FindFirstOrEnd(It, FAsciiSet(" ")) - It);
	UE_LOGFMT(LogNessEngine, Display, "Loading {AssetString}...", AssetString);

	if (AssetString == TEXT("maps"))
	{
		LoadObjectsAll(Objects, true, MountPathsFilter);
	}
	else if (AssetString == TEXT("all"))
	{
		LoadObjectsAll(Objects, false, MountPathsFilter);
	}
	else if (AssetString == TEXT("test"))
	{
		LoadObjectsTest(Objects);
	}
	else if (AssetString.StartsWith(TEXT("file:")))
	{
		LoadObjectsFile(Objects, AssetString);
	}
	else
	{
		LoadObjectsString(Objects, AssetString);
	}


	FlushAsyncOperations(TEXT("InitialFlush"));
	return Objects;
}

static TArray<FName> ParseSkipAssets(FStringView Params)
{
	TArray<FName> SkipPackages;

	constexpr FStringView SkipAssetsSwitch = TEXTVIEW("-skipassets=");
	if (int32 Index = Params.Find(SkipAssetsSwitch); Index == INDEX_NONE)
	{
		return SkipPackages;
	}
	else
	{
		Params.RightChopInline(Index + SkipAssetsSwitch.Len());
	}

	const TCHAR* It = Params.GetData();
	FStringView ListString(It, FAsciiSet::FindFirstOrEnd(It, FAsciiSet(" ")) - It);

	while (!ListString.IsEmpty())
	{
		int32 CommaIdx;
		const bool bHasMore = ListString.FindChar(',', CommaIdx);
		FStringView PackageStr = bHasMore ? ListString.Left(CommaIdx) : ListString;
		ListString.RightChopInline(bHasMore ? CommaIdx + 1 : ListString.Len());

		if (!PackageStr.IsEmpty())
		{
			SkipPackages.AddUnique(FName(PackageStr));
		}
	}

	UE_LOGFMT(LogNessEngine, Display, "Skipping {Num} packages...", SkipPackages.Num());
	return SkipPackages;
}

static Ness::UE::ESandboxMode ParseSandboxMode(FStringView Params)
{
	using namespace Ness::UE;

	constexpr FStringView SandboxSwitch = TEXTVIEW("-sb=");
	const int32 Index = Params.Find(SandboxSwitch);
	if (Index == INDEX_NONE)
	{
		return ESandboxMode::Wipe;
	}

	const TCHAR* It = Params.GetData() + Index + SandboxSwitch.Len();
	const FStringView Value(It, FAsciiSet::FindFirstOrEnd(It, FAsciiSet(" ")) - It);
	if (Value.Equals(TEXTVIEW("resave"), ESearchCase::IgnoreCase))
	{
		return ESandboxMode::Resave;
	}
	if (Value.Equals(TEXTVIEW("reuse"), ESearchCase::IgnoreCase))
	{
		return ESandboxMode::Reuse;
	}
	if (Value.Equals(TEXTVIEW("bypass"), ESearchCase::IgnoreCase))
	{
		return ESandboxMode::Bypass;
	}
	return ESandboxMode::Wipe;
}

static Ness::UE::EPrint ParsePrintFlags(FStringView Params)
{
	using namespace Ness::UE;
	EPrint PrintFlags = EPrint::None;
	if (Params.Find(TEXT("-text")) != INDEX_NONE)
	{
		PrintFlags |= EPrint::Stringify | EPrint::Yaml | EPrint::Json;
	}
	if (Params.Find(TEXT("-stringify")) != INDEX_NONE)
	{
		PrintFlags |= EPrint::Stringify;
	}
	if (Params.Find(TEXT("-yaml")) != INDEX_NONE)
	{
		PrintFlags |= EPrint::Yaml;
	}
	if (Params.Find(TEXT("-json")) != INDEX_NONE)
	{
		PrintFlags |= EPrint::Json;
	}
	return PrintFlags;
}

static FName GenerateDroppedPackageName(FName Name, int32 NewNumber = INDEX_NONE)
{
	if (NewNumber == INDEX_NONE)
	{
		return MakeUniqueObjectName(nullptr, UPackage::StaticClass(), NAME_TrashedPackage);
	}
	// Transform /Game/Package_01 which is represented as "/Game/Package" and number 1 into being
	// represented as "/Game/Package_01" and number 0, so that number 0 can be replace by the new number.
	// This works for packages named: /Game/Package_01, /Game/Package_02, ..., /Game/Package_10
	if (Name.GetNumber())
	{
		Name = FName(*Name.ToString(), 0);
	}
	return FName(Name, NewNumber + 1);
}

// Code inspired by UPackageTools::ReloadPackages
static void DropPackages(TArray<UPackage*>&& Packages, int32 NewNumber)
{
	// Silence benign per package warning "FPathExistence failed to gather correct capitalization" warning per package.
	// It is triggered from BP->ClearEditorReferences() that forces an AR scan and the GetFilenameOnDisk with the sandbox 
	// active does not match the original GetFilenameOnDisk path cached on boot.
	FSelfRegisteringExec::StaticExec(nullptr, TEXT("log LogAssetRegistry Error"), *GLog);
	ON_SCOPE_EXIT { FSelfRegisteringExec::StaticExec(nullptr, TEXT("log LogAssetRegistry Log"), *GLog); };

	FlushAsyncOperations(TEXT("DropPackages"));

	TArray<UObject*> AllObjects;
	TArray<UObject*> ObjectsInPackage;
	TArray<FName> NewNames;

	SortPackagesForReload(Packages);
	NewNames.Reserve(Packages.Num());
	AllObjects.Reserve(10*Packages.Num());
	for (UPackage* Package : Packages)
	{
		GetObjectsWithPackage(Package, ObjectsInPackage, EGetObjectsFlags::IncludeNestedObjects, RF_Transient, EInternalObjectFlags::Garbage);
		AllObjects.Append(ObjectsInPackage);
		FName NewName = GenerateDroppedPackageName(Package->GetFName(), NewNumber);
		NewNames.Add(NewName);
		UE_LOGFMT(LogNessEngine, Log, " Dropping package {Package} with {Num} objects => {NewName}",
			Package->GetFName(), ObjectsInPackage.Num(), NewName);
		ObjectsInPackage.Reset();
	}

	FCoreDelegates::CleanupUnloadingObjects.Broadcast(AllObjects);

#if WITH_EDITOR
	for (UObject* Obj : AllObjects)
	{
		// Asset manager can hold hard references to this object and prevent GC
		{
			const FPrimaryAssetId PrimaryAssetId = UAssetManager::Get().GetPrimaryAssetIdForObject(Obj);
			if (PrimaryAssetId.IsValid())
			{
				UAssetManager::Get().UnloadPrimaryAsset(PrimaryAssetId);
			}
		}

		if (UBlueprint* BP = Cast<UBlueprint>(Obj))
		{
			BP->ClearEditorReferences();

			// Remove from cached dependent lists.
			for (const TWeakObjectPtr<UBlueprint> Dependency : BP->CachedDependencies)
			{
				if (UBlueprint* ResolvedDependency = Dependency.Get())
				{
					ResolvedDependency->CachedDependents.Remove(BP);
				}
			}

			BP->CachedDependencies.Reset();

			// Remove from cached dependency lists.
			for (const TWeakObjectPtr<UBlueprint> Dependent : BP->CachedDependents)
			{
				if (UBlueprint* ResolvedDependent = Dependent.Get())
				{
					ResolvedDependent->CachedDependencies.Remove(BP);
				}
			}

			BP->CachedDependents.Reset();
		}
		else if (UBlueprintGeneratedClass* BPGC = Cast<UBlueprintGeneratedClass>(Obj))
		{
			FKismetEditorUtilities::OnBlueprintGeneratedClassUnloaded.Broadcast(BPGC);
		}
		// else if (UWorld* World = Cast<UWorld>(Obj))
		// {
		// 	if (World->bIsWorldInitialized)
		// 	{
		// 		World->CleanupWorld();
		// 	}
		// }
	}
#endif

	for (UObject* Obj : AllObjects)
	{
		Obj->SetFlags(RF_NewerVersionExists);
	}

	for (int32 I = 0; I < Packages.Num(); ++I)
	{
		Packages[I]->Rename(*NewNames[I].ToString(), nullptr, REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
		Packages[I]->SetFlags(RF_NewerVersionExists);
	}
}

// ALevelEntity::PreSaveFromRoot called during save requires a verse::level_entity
// that is created from PreRegisterAllComponents.
static void InitWorlds()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(InitWorlds);

	UE_LOGFMT(LogNessEngine, Display, "Init worlds...");

	// Code inspired by UE::Cook::FCookDirector::ValidateSourcePackage
	FWorldInitializationValues IVS;
	IVS.AllowAudioPlayback(false);
	IVS.RequiresHitProxies(false);
	IVS.ShouldSimulatePhysics(false);
	IVS.EnableTraceCollision(true);
	IVS.SetTransactional(false);
	IVS.CreateWorldPartition(true);
	IVS.CreateAISystem(false);
	IVS.CreateNavigation(false);

	for (TObjectIterator<UWorld> It; It; ++It)
	{
		if (!It->bIsWorldInitialized)
		{
			UE_LOGFMT(LogNessEngine, Log, "Init world {World}...", It->GetFName());
			It->InitWorld(IVS);
			It->UpdateWorldComponents(true, true);
		}
	}
}

struct FScopedSandboxFile
{
	FScopedSandboxFile(const FString& SandboxDir)
	{
		Sandbox = FSandboxPlatformFile::Create(/*bEntireEngineWillUseThisSandbox*/ false);
		IPlatformFile& CurrentTop = FPlatformFileManager::Get().GetPlatformFile();
		if (Sandbox->Initialize(&CurrentTop, *FString::Printf(TEXT("-Sandbox=%s"), *SandboxDir)))
		{
			bInserted = FPlatformFileManager::Get().InsertPlatformFile(Sandbox.Get());
		}
		checkf(bInserted, TEXT("Failed to mount sandbox at %s"), *SandboxDir);
		UE_LOGFMT(LogNessEngine, Display, "Mounted sandbox at {Dir}", *Sandbox->GetSandboxDirectory());
	}

	~FScopedSandboxFile()
	{
		if (bInserted)
		{
			FPlatformFileManager::Get().RemovePlatformFile(Sandbox.Get());
		}
	}

	TUniquePtr<FSandboxPlatformFile> Sandbox;
	bool bInserted = false;
};

//////////////////////////////////////////////////////////////////////////

UNessMemoryRoundtripCommandlet::UNessMemoryRoundtripCommandlet(const FObjectInitializer& Init)
: Super(Init)
{}

int32 UNessMemoryRoundtripCommandlet::Main(const FString& Params)
{
	using namespace Ness::UE;

	TArray<UObject*> Objects = LoadObjects(Params);
	TArray<FName> SkipPackages = ParseSkipAssets(Params);
	ERoundtrip RoundtripFlags = ERoundtrip::UPS | ERoundtrip::TPS;
	EPrint PrintFlags = ParsePrintFlags(Params);

	InitWorlds();

	UE_LOGFMT(LogNessEngine, Display, "Starting memory roundtrip test...");

	const int32 NumDiffs = RoundtripViaPlainBatch(Objects, SkipPackages, RoundtripFlags, PrintFlags);
	const uint8 ExitCode = NumDiffs != 0 ? 1 : 0;
	
	UE_LOGFMT(LogNessEngine, Display, "Done!");
	TRACE_CPUPROFILER_EVENT_FLUSH();
	FPlatformMisc::RequestExitWithStatus(true, ExitCode, TEXT("NessMemoryRoundtrip"));
	return NumDiffs; // never reached
}

UNessLinkerRoundtripCommandlet::UNessLinkerRoundtripCommandlet(const FObjectInitializer& Init)
: Super(Init)
{}

int32 UNessLinkerRoundtripCommandlet::Main(const FString& Params)
{
	using namespace Ness::UE;

	TArray<UObject*> Objects = LoadObjects(Params);
	TArray<FName> SkipPackages = ParseSkipAssets(Params);
	ESandboxMode SandboxMode = ParseSandboxMode(Params);
	EPrint PrintFlags = ParsePrintFlags(Params);

	InitWorlds();

	UE_LOGFMT(LogNessEngine, Display, "Starting linker roundtrip test...");

 	FLinkerRoundtrip Roundtrip(SandboxMode);
	FString SandboxDir = Roundtrip.Save(Objects, SkipPackages, PrintFlags);

	TOptional<FScopedSandboxFile> Sandbox;
	if (SandboxMode != ESandboxMode::Bypass)
	{
		Sandbox.Emplace(SandboxDir);
	}
	else
	{
		UE_LOGFMT(LogNessEngine, Display, "Bypassing the sandbox, diffing loads of the original package files");
	}
	const int32 NumDiffs = Roundtrip.LoadAndDiff(GetLinkerDiffSettings(), DropPackages);
	const uint8 ExitCode = NumDiffs != 0 ? 1 : 0;

	UE_LOGFMT(LogNessEngine, Display, "Done!");
	TRACE_CPUPROFILER_EVENT_FLUSH();
	FPlatformMisc::RequestExitWithStatus(true, ExitCode, TEXT("NessLinkerRoundtrip"));
	return NumDiffs; // never reached
}

////////////////////////////////////////////////////////////////////////////////
UNessResaveCommandlet::UNessResaveCommandlet(const FObjectInitializer& Init)
: Super(Init)
{
}

////////////////////////////////////////////////////////////////////////////////
int32 UNessResaveCommandlet::Main(const FString& Params)
{
	using namespace Ness::UE;

	InitWorlds();

	TArray<UObject*> Objects = LoadObjects(Params);
	TArray<FName> SkipPackages = ParseSkipAssets(Params);
	EPrint PrintFlags = ParsePrintFlags(Params);

	return ResavePackages(MoveTemp(Objects), SkipPackages, PrintFlags);
}
