// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cooker/EditorCookHost.h"

#include "Algo/Sort.h"
#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetData.h"
#include "Commandlets/ShaderPipelineCacheToolsCommandlet.h"
#include "Cooker/CookDependency.h"
#include "Cooker/ODSCClientData.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "EditorCommandLineUtils.h"
#include "Engine/AssetManager.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Engine/WorldComposition.h"
#include "GameDelegates.h"
#include "Kismet2/BlueprintGraphBridge.h"
#include "MaterialShared.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageAccessTracking.h"
#include "ObjectTools.h"
#include "PackageHelperFunctions.h"
#include "ShaderCompiler.h"
#include "ShaderStats.h"
#include "ShaderStatsCollector.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"
#include "ThumbnailExternalCache.h"
#include "TickableEditorObject.h"
#include "UObject/ICookInfo.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"
#include "UnrealEdMisc.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Cooker/CookImportsChecker.h"
#include "Cooker/CookPackageArtifacts.h"
#include "Editor/IEditorKismetUtilsProvider.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/LevelScriptActor.h"
#include "Engine/LevelScriptBlueprint.h"
#include "Factories/BlueprintFactory.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "UObject/ObjectRedirector.h"
#endif

namespace UE::Cook
{

static UEditorEngine& GetEditor()
{
	// Programs that build against the editor without a UEditorEngine (e.g. UnrealConsole) must not drive the cooker.
	checkf(GEditor, TEXT("The cook server requires a live UEditorEngine."));
	return *GEditor;
}

class FEditorShaderRecompileRequest final : public IShaderRecompileRequest
{
public:
	FEditorShaderRecompileRequest(const FString& PlatformName, FArchive& Ar)
		: Data(PlatformName, &ModifiedFiles, &MeshMaterialMaps, &GlobalShaderMap)
	{
		Ar << Data;
		Data.LoadedMaterialsToRecompile = &LoadedMaterials;
		Data.ODSCCustomLoadMaterial = &FODSCClientData::FindMaterial;
	}

	virtual void Recompile(const FString& OutputDirectory) override
	{
		if (Data.CommandType != ODSCRecompileCommand::ResetMaterialCache)
		{
			FODSCClientData::ReloadChangedPackages();
			RecompileShadersForRemote(Data, OutputDirectory);
		}
		// Released here, on the game thread, so that the materials can be collected before the waiting connection thread wakes up.
		LoadedMaterials.Empty();
	}

	virtual void WriteResult(FArchive& Ar) override
	{
		Ar << MeshMaterialMaps;
		Ar << GlobalShaderMap;
	}

private:
	TArray<FString> ModifiedFiles;
	TArray<uint8> MeshMaterialMaps;
	TArray<uint8> GlobalShaderMap;
	TArray<TStrongObjectPtr<UMaterialInterface>> LoadedMaterials;
	FShaderRecompileData Data;
};

void FEditorCookHost::SkipShaderCompilation(bool bSkip)
{
	GShaderCompilingManager->SkipShaderCompilation(bSkip);
}

void FEditorCookHost::SetAllowForIncompleteShaderMaps(bool bAllow)
{
	GShaderCompilingManager->SetAllowForIncompleteShaderMaps(bAllow);
}

bool FEditorCookHost::IsCompilingShaders() const
{
	return GShaderCompilingManager->IsCompiling();
}

int32 FEditorCookHost::GetNumRemainingShaderJobs() const
{
	return GShaderCompilingManager->GetNumRemainingJobs();
}

void FEditorCookHost::ProcessAsyncShaderResults(float TimeSlice)
{
	GShaderCompilingManager->ProcessAsyncResults(TimeSlice, false /* bBlockOnGlobalShaderCompletion */);
}

void FEditorCookHost::OnMachineResourcesChanged(int32 NumCores, int32 NumCoresIncludingHyperthreads)
{
	GShaderCompilingManager->OnMachineResourcesChanged(NumCores, NumCoresIncludingHyperthreads);
}

FString FEditorCookHost::GetAbsoluteShaderDebugInfoDirectory() const
{
	return GShaderCompilingManager->GetAbsoluteShaderDebugInfoDirectory();
}

void FEditorCookHost::RecompileGlobalShaders(const FString& PlatformName, bool bChangedOnly, const FString& OutputDirectory)
{
	TArray<uint8> GlobalShaderMap;
	FShaderRecompileData Data(PlatformName, SP_NumPlatforms, bChangedOnly ? ODSCRecompileCommand::Changed : ODSCRecompileCommand::Global, nullptr, nullptr, &GlobalShaderMap);
	Data.ODSCCustomLoadMaterial = &FODSCClientData::FindMaterial;
	RecompileShadersForRemote(Data, OutputDirectory);
}

TUniquePtr<IShaderRecompileRequest> FEditorCookHost::ReadShaderRecompileRequest(const FString& PlatformName, FArchive& Ar)
{
	return MakeUnique<FEditorShaderRecompileRequest>(PlatformName, Ar);
}

bool FEditorCookHost::RecompileChangedShaders(const FString& PlatformName)
{
	return RecompileChangedShadersForPlatform(PlatformName);
}

int32 FEditorCookHost::RunShaderPipelineCacheTools(const FString& Args)
{
	return UShaderPipelineCacheToolsCommandlet::StaticMain(Args);
}

IMPCollector* FEditorCookHost::CreateShaderStatsCollector(bool bDirector)
{
	return new FShaderStatsAggregator(bDirector ? FShaderStatsAggregator::EMode::Director : FShaderStatsAggregator::EMode::Worker);
}

void FEditorCookHost::ShutdownShaderCompilers(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TConstArrayView<FString> MetadataDirectories)
{
	::ShutdownShaderCompilers(TargetPlatforms, MetadataDirectories);
}

const FGuid& FEditorCookHost::GetMaterialShaderMapDDCGuid() const
{
	return ::GetMaterialShaderMapDDCGuid();
}

const FGuid& FEditorCookHost::GetGlobalShaderMapDDCGuid() const
{
	return ::GetGlobalShaderMapDDCGuid();
}

void FEditorCookHost::WriteShaderStats()
{
	FShaderStatsFunctions::WriteShaderStats();
}

TSharedPtr<FJsonObject> FEditorCookHost::GetShaderCompilerStats() const
{
	FShaderCompilerStats Stats;
	GShaderCompilingManager->GetLocalStats(Stats);
	return Stats.ToJson();
}

void FEditorCookHost::ProcessAsyncAssetTasks(TFunctionRef<void(UPackage*, bool)> PackageScope)
{
	FAssetCompilingManager& Manager = FAssetCompilingManager::Get();
	FDelegateHandle Handle = Manager.OnPackageScopeEvent().AddLambda(PackageScope);
	Manager.ProcessAsyncTasks(true);
	Manager.OnPackageScopeEvent().Remove(Handle);
}

void FEditorCookHost::TickCookObjects(float DeltaSeconds, bool bCookComplete)
{
	FTickableCookObject::TickObjects(DeltaSeconds, bCookComplete);
}

bool FEditorCookHost::IsMapClass(const UClass* Class) const
{
	return Class && (Class->IsChildOf(UWorld::StaticClass()) || Class->IsChildOf(ULevel::StaticClass()));
}

void FEditorCookHost::LoadMapListFromIni(const FString& Section, TArray<FString>& OutMaps)
{
	GetEditor().LoadMapListFromIni(Section, OutMaps);
}

UObject* FEditorCookHost::FindMap(UPackage* Package)
{
	return UWorld::FindWorldInPackage(Package);
}

void FEditorCookHost::FixupLoadedMap(UObject* Map)
{
	CastChecked<UWorld>(Map)->PersistentLevel->HandleLegacyMapBuildData();
}

void FEditorCookHost::CollectMapTilesToCook(UObject* Map, TArray<FString>& OutPackages)
{
	if (UWorldComposition* WorldComposition = CastChecked<UWorld>(Map)->WorldComposition)
	{
		WorldComposition->CollectTilesToCook(OutPackages);
	}
}

bool FEditorCookHost::BeginMapValidation(UObject* Map)
{
	UWorld* World = CastChecked<UWorld>(Map);
	if (World->bIsWorldInitialized)
	{
		return false;
	}

	FWorldInitializationValues IVS;
	IVS.AllowAudioPlayback(false);
	IVS.RequiresHitProxies(false);
	IVS.ShouldSimulatePhysics(false);
	IVS.EnableTraceCollision(true);
	IVS.SetTransactional(false);
	IVS.CreateWorldPartition(true);
	IVS.CreateAISystem(false);
	IVS.CreateNavigation(false);

	World->InitWorld(IVS);
	World->UpdateWorldComponents(true, false);
	return true;
}

void FEditorCookHost::CheckMap(UObject* Map)
{
	GetEditor().Exec(CastChecked<UWorld>(Map), TEXT("MAP CHECK"));
}

void FEditorCookHost::EndMapValidation(UObject* Map)
{
	UWorld* World = CastChecked<UWorld>(Map);
	checkf(World->bIsWorldInitialized, TEXT("EndMapValidation called on a world that is not initialized"));

	World->ClearWorldComponents();
	World->CleanupWorld();
	World->SetPhysicsScene(nullptr);
}

bool FEditorCookHost::BeginMapSaves(UObject* Map, bool& bOutForced)
{
	bOutForced = false;
	UWorld* World = CastChecked<UWorld>(Map);
	if (!GetEditor().InitializePhysicsSceneForSaveIfNecessary(World, bOutForced))
	{
		return false;
	}

	// Same policy as UEditorEngine::BeginEditorSave: a world its loader asked to keep initialized must stay
	// initialized after the save, so its teardown must not tear the world down
	if (bOutForced)
	{
		FLinkerLoad* LinkerLoad = World->GetPackage()->GetLinker();
		if (LinkerLoad && LinkerLoad->GetInstancingContext().HasTag(UWorld::KeepInitializedDuringLoadTag))
		{
			bOutForced = false;
		}
	}
	return true;
}

void FEditorCookHost::EndMapSaves(UObject* Map, bool bForced)
{
	GetEditor().CleanupPhysicsSceneThatWasInitializedForSave(CastChecked<UWorld>(Map), bForced);
}

FSavePackageResultStruct FEditorCookHost::SavePackage(UPackage* Package, UObject* Asset, const TCHAR* Filename, const FSavePackageArgs& SaveArgs)
{
	return GetEditor().Save(Package, Asset, Filename, SaveArgs);
}

UE::Tasks::TTask<FSavePackageResultStruct> FEditorCookHost::SavePackageAsync(UPackage* Package, UObject* Asset, const TCHAR* Filename, const FSavePackageArgs& SaveArgs)
{
	return GetEditor().SaveAsync(Package, Asset, Filename, SaveArgs);
}

bool FEditorCookHost::VerifyCanCookPackage(ICookInfo* CookInfo, FName PackageName, bool bLogError) const
{
	return UAssetManager::Get().VerifyCanCookPackage(CookInfo, PackageName, bLogError);
}

bool FEditorCookHost::ShouldCookForPlatform(const UPackage* Package, const ITargetPlatform* TargetPlatform) const
{
	return UAssetManager::Get().ShouldCookForPlatform(Package, TargetPlatform);
}

bool FEditorCookHost::ShouldCookForPlatformBeforeLoad(FName PackageName, uint32 PackageFlags, const ITargetPlatform* TargetPlatform) const
{
	const UAssetManager* AssetManager = UAssetManager::GetIfInitialized();
	return !AssetManager || AssetManager->ShouldCookForPlatformBeforeLoad(PackageName, PackageFlags, TargetPlatform);
}

void FEditorCookHost::ModifyCook(ICookInfo& CookInfo, TMap<FName, FPackageCookRule>& InOutRules)
{
	UAssetManager::Get().ModifyCook(CookInfo, InOutRules);
}

void FEditorCookHost::ModifyDLCCook(ICookInfo& CookInfo, TMap<FName, FPackageCookRule>& InOutRules)
{
	UAssetManager::Get().ModifyDLCCook(CookInfo, InOutRules);
}

void FEditorCookHost::ModifyDLCBasePackages(const ITargetPlatform* TargetPlatform, TArray<FName>& InOutPackages, TSet<FName>& OutPackagesToClearResults) const
{
	UAssetManager::Get().ModifyDLCBasePackages(TargetPlatform, InOutPackages, OutPackagesToClearResults);
}

void FEditorCookHost::ModifyCookReferences(FName PackageName, TArray<FName>& OutReferences)
{
	UAssetManager::Get().ModifyCookReferences(PackageName, OutReferences);
}

bool FEditorCookHost::HandleCookCommand(FStringView Token)
{
	return UAssetManager::Get().HandleCookCommand(Token);
}

bool FEditorCookHost::BroadcastModifyCookDelegate(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TArray<FName>& InOutPackagesToCook, TArray<FName>& InOutPackagesToNeverCook)
{
	FModifyCookDelegate& Delegate = FGameDelegates::Get().GetModifyCookDelegate();
	if (!Delegate.IsBound())
	{
		return false;
	}
	Delegate.Broadcast(TargetPlatforms, InOutPackagesToCook, InOutPackagesToNeverCook);
	return true;
}

bool FEditorCookHost::FindProjectPackages(const FString& Wildcard, bool bMapsOnly, bool bNoDeveloperPackages, TArray<FString>& OutFilenames)
{
	uint8 PackageFilter = NORMALIZE_DefaultFlags | NORMALIZE_ExcludeEnginePackages | NORMALIZE_ExcludeLocalizedPackages;
	if (bMapsOnly)
	{
		PackageFilter |= NORMALIZE_ExcludeContentPackages;
	}
	if (bNoDeveloperPackages)
	{
		PackageFilter |= NORMALIZE_ExcludeDeveloperPackages;
	}

	TArray<FString> Unused;
	return NormalizePackageNames(Unused, OutFilenames, Wildcard, PackageFilter);
}

const FString& FEditorCookHost::GetCachedEditorThumbnailsFilename() const
{
	return FThumbnailExternalCache::GetCachedEditorThumbnailsFilename();
}

void FEditorCookHost::SaveEditorThumbnails(const FString& Filename, TArray<FAssetData>& Assets)
{
	FThumbnailExternalCacheSettings Settings;
	// Convert lossless thumbnails to lossy to save space
	Settings.bRecompressLossless = true;
	Settings.MaxImageSize = ThumbnailTools::DefaultThumbnailSize;

	// Sort to be deterministic
	FThumbnailExternalCache::SortAssetDatas(Assets);
	FThumbnailExternalCache::Get().SaveExternalCache(Filename, Assets, Settings);
}

/**
 * Every valid, non-transient blueprint in Package: top-level ones and nested ones, such as a level script blueprint
 * (outered to its ULevel) or a sequence director blueprint. Objects with another external package (one file per actor)
 * belong to that package. Blueprints and structs hold no blueprints, so their subobjects are not visited.
 */
static void GetPackageBlueprints(const UPackage* Package, TArray<UBlueprint*>& OutBlueprints)
{
	TArray<UObject*> PendingObjects;
	GetObjectsWithPackage(Package, PendingObjects, EGetObjectsFlags::None, RF_Transient);
	TArray<UObject*> Inners;
	while (!PendingObjects.IsEmpty())
	{
		UObject* Object = PendingObjects.Pop(EAllowShrinking::No);
		if (!IsValid(Object))
		{
			continue;
		}
		if (UBlueprint* Blueprint = Cast<UBlueprint>(Object))
		{
			OutBlueprints.Add(Blueprint);
			continue;
		}
		if (Object->IsA<UStruct>())
		{
			continue;
		}
		Inners.Reset();
		GetObjectsWithOuter(Object, Inners, EGetObjectsFlags::None, RF_Transient);
		for (UObject* Inner : Inners)
		{
			const UPackage* ExternalPackage = Inner->GetExternalPackage();
			if (!ExternalPackage || ExternalPackage == Package)
			{
				PendingObjects.Add(Inner);
			}
		}
	}
}

/**
 * The blueprints and user-defined structs whose changes recompile Blueprint: the set
 * FBlueprintEditorUtils::EnsureCachedDependenciesUpToDate caches, including the dependencies of the macro libraries it
 * uses. Gathered from the current graphs; Blueprint's CachedDependencies and its up-to-date flag are neither read nor
 * written.
 */
static void GatherBlueprintCompileDependencies(const UBlueprint* Blueprint,
	TSet<TWeakObjectPtr<UBlueprint>>& OutDependencies, TSet<TWeakObjectPtr<UStruct>>& OutUDSDependencies)
{
	IBlueprintGraphBridge& Bridge = GetBlueprintGraphBridge();
	Bridge.GatherDependencies(Blueprint, OutDependencies, OutUDSDependencies);

	TArray<const UBlueprint*, TInlineAllocator<8>> PendingMacroLibraries;
	TSet<const UBlueprint*> QueuedMacroLibraries;
	auto QueueMacroLibraries = [Blueprint, &PendingMacroLibraries, &QueuedMacroLibraries]
		(const TSet<TWeakObjectPtr<UBlueprint>>& Dependencies)
		{
			for (const TWeakObjectPtr<UBlueprint>& Dependency : Dependencies)
			{
				const UBlueprint* DependencyBlueprint = Dependency.Get();
				if (DependencyBlueprint && DependencyBlueprint != Blueprint
					&& DependencyBlueprint->BlueprintType == BPTYPE_MacroLibrary)
				{
					bool bAlreadyQueued = false;
					QueuedMacroLibraries.Add(DependencyBlueprint, &bAlreadyQueued);
					if (!bAlreadyQueued)
					{
						PendingMacroLibraries.Add(DependencyBlueprint);
					}
				}
			}
		};
	QueueMacroLibraries(OutDependencies);

	TSet<TWeakObjectPtr<UBlueprint>> MacroDependencies;
	TSet<TWeakObjectPtr<UStruct>> MacroUDSDependencies;
	while (!PendingMacroLibraries.IsEmpty())
	{
		const UBlueprint* MacroLibrary = PendingMacroLibraries.Pop(EAllowShrinking::No);
		MacroDependencies.Reset();
		MacroUDSDependencies.Reset();
		Bridge.GatherDependencies(MacroLibrary, MacroDependencies, MacroUDSDependencies);
		QueueMacroLibraries(MacroDependencies);
		OutDependencies.Append(MacroDependencies);
		OutUDSDependencies.Append(MacroUDSDependencies);
	}
}

/**
 * Declares the packages the compile of every blueprint in the package depends on (non-native parents, interfaces,
 * dependency blueprints and user-defined structs), including nested blueprints such as the level script blueprint.
 * Declared rather than tracked, so they do not depend on which process compiled the blueprint, and gathered from the
 * graphs rather than read from UBlueprint::CachedDependencies, which can be stale while flagged up to date and holds
 * weak pointers that a garbage collection can clear.
 */
void FEditorCookHost::AddBlueprintCompileDependencies(const UPackage* Package, TArray<FCookDependency>& OutDependencies)
{
	// The blueprint graph bridge, and blueprint and class state, are game thread only.
	check(IsInGameThread());
	UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED();

	const FName PackageName = Package->GetFName();
	TArray<FName, TInlineAllocator<8>> HierarchyPackages;
	auto AddPackageOf = [&HierarchyPackages, PackageName](const UStruct* Struct)
		{
			const FName StructPackage = Struct->GetPackage()->GetFName();
			if (StructPackage != PackageName)
			{
				HierarchyPackages.AddUnique(StructPackage);
			}
		};
	auto AddNonNativeClass = [&AddPackageOf](const UClass* Class)
		{
			if (Class && !Class->HasAnyClassFlags(CLASS_Native))
			{
				AddPackageOf(Class);
			}
		};

	// Collected first: gathering the dependencies must not run under the UObject hash lock.
	TArray<UBlueprint*> Blueprints;
	GetPackageBlueprints(Package, Blueprints);
	TSet<TWeakObjectPtr<UBlueprint>> CompileDependencies;
	TSet<TWeakObjectPtr<UStruct>> CompileUDSDependencies;
	for (const UBlueprint* Blueprint : Blueprints)
	{
		for (const UClass* Class = Blueprint->ParentClass; Class && !Class->HasAnyClassFlags(CLASS_Native);
			Class = Class->GetSuperClass())
		{
			AddNonNativeClass(Class);
		}
		for (const FBPInterfaceDescription& InterfaceDescription : Blueprint->ImplementedInterfaces)
		{
			AddNonNativeClass(InterfaceDescription.Interface.Get());
		}

		CompileDependencies.Reset();
		CompileUDSDependencies.Reset();
		GatherBlueprintCompileDependencies(Blueprint, CompileDependencies, CompileUDSDependencies);
		for (const TWeakObjectPtr<UBlueprint>& Dependency : CompileDependencies)
		{
			if (const UBlueprint* DependencyBlueprint = Dependency.Get())
			{
				AddNonNativeClass(DependencyBlueprint->GeneratedClass);
			}
		}
		for (const TWeakObjectPtr<UStruct>& Dependency : CompileUDSDependencies)
		{
			if (const UStruct* Struct = Dependency.Get(); Struct && !Struct->IsNative())
			{
				AddPackageOf(Struct);
			}
		}
	}

	Algo::Sort(HierarchyPackages, FNameLexicalLess());
	for (FName HierarchyPackage : HierarchyPackages)
	{
		OutDependencies.Add(FCookDependency::Package(HierarchyPackage));
	}
}

void FEditorCookHost::ExecDeferredCommands()
{
	for (const FString& DeferredCommand : GEngine->DeferredCommands)
	{
		GEngine->Exec(GWorld, *DeferredCommand, *GLog);
	}
	GEngine->DeferredCommands.Empty();
}

void FEditorCookHost::ExecConsoleCommand(const TCHAR* Command)
{
	GEngine->Exec(nullptr, Command);
}

FString FEditorCookHost::GetCookWorkerExecutablePath() const
{
	return FUnrealEdMisc::Get().GetProjectEditorBinaryPath();
}

bool FEditorCookHost::WasLaunchedByEditor() const
{
	return !FPlatformMisc::GetEnvironmentVariable(GEditorUIPidVariable).IsEmpty();
}

IAssetRegistryGeneratorHost& FEditorCookHost::GetAssetRegistryGeneratorHost()
{
	return AssetRegistryGeneratorHost;
}

} // namespace UE::Cook

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Cook::EditorCookHostTests
{

/** A compiled blueprint of ParentClass in a new transient package. Null if the editor cannot create one. */
static UBlueprint* CreateTestBlueprint(const TCHAR* PackageName, const TCHAR* BlueprintName, UClass* ParentClass)
{
	UPackage* Package = CreatePackage(PackageName);
	Package->SetFlags(RF_Transient);
	UBlueprintFactory* Factory = NewObject<UBlueprintFactory>();
	Factory->ParentClass = ParentClass;
	Factory->bSkipClassPicker = true;
	return Cast<UBlueprint>(Factory->FactoryCreateNew(UBlueprint::StaticClass(), Package, BlueprintName,
		RF_Public | RF_Standalone | RF_Transient, nullptr, GWarn));
}

static void AddExport(FImportsCheckerData& Data, FName ObjectName, int32 ParentId)
{
	FImportExportNode& Node = Data.Exports.AddDefaulted_GetRef();
	Node.ObjectName = ObjectName;
	Node.ParentId = ParentId;
}

} // namespace UE::Cook::EditorCookHostTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookPackageArtifactsClassChainTest,
	"System.Core.Cooker.PackageArtifacts.ClassChainDependencies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCookPackageArtifactsClassChainTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cook;
	using namespace UE::Cook::EditorCookHostTests;

	UBlueprint* ParentBlueprint = CreateTestBlueprint(TEXT("/Temp/CookPackageArtifactsTest/ParentBP"), TEXT("ParentBP"),
		AActor::StaticClass());
	if (!ParentBlueprint || !ParentBlueprint->GeneratedClass)
	{
		AddError(TEXT("Could not create a blueprint of AActor."));
		return false;
	}
	UBlueprint* ChildBlueprint = CreateTestBlueprint(TEXT("/Temp/CookPackageArtifactsTest/ChildBP"), TEXT("ChildBP"),
		ParentBlueprint->GeneratedClass);
	if (!ChildBlueprint || !ChildBlueprint->GeneratedClass)
	{
		AddError(TEXT("Could not create a child blueprint."));
		return false;
	}
	const FName ParentPackageName = ParentBlueprint->GetPackage()->GetFName();
	const FName ChildPackageName = ChildBlueprint->GetPackage()->GetFName();

	// Saved exports: an instance of the child class and a native object. The class chain of the instance is recorded,
	// in lexical order; the native object contributes nothing.
	UPackage* InstancePackage = CreatePackage(TEXT("/Temp/CookPackageArtifactsTest/Instances"));
	InstancePackage->SetFlags(RF_Transient);
	UObject* Instance = NewObject<UObject>(InstancePackage, ChildBlueprint->GeneratedClass, TEXT("ChildInstance"),
		RF_Transient);
	UObject* NativeInstance = NewObject<UObjectRedirector>(InstancePackage, TEXT("NativeInstance"), RF_Transient);
	FImportsCheckerData Exports;
	AddExport(Exports, InstancePackage->GetFName(), -1);
	AddExport(Exports, Instance->GetFName(), 0);
	AddExport(Exports, NativeInstance->GetFName(), 0);
	TArray<FName> ClassPackages = GetSavedExportClassChainPackages(InstancePackage, Exports);
	if (TestEqual(TEXT("Both blueprint packages are recorded"), ClassPackages.Num(), 2))
	{
		TestEqual(TEXT("Child package first"), ClassPackages[0], ChildPackageName);
		TestEqual(TEXT("Parent package second"), ClassPackages[1], ParentPackageName);
	}

	// Only listed exports count.
	FImportsCheckerData PackageOnly;
	AddExport(PackageOnly, InstancePackage->GetFName(), -1);
	TestEqual(TEXT("No exports, no class packages"),
		GetSavedExportClassChainPackages(InstancePackage, PackageOnly).Num(), 0);

	// The saving package itself is excluded: the child class default object depends only on the parent's package.
	FImportsCheckerData ChildExports;
	AddExport(ChildExports, ChildPackageName, -1);
	AddExport(ChildExports, ChildBlueprint->GeneratedClass->GetDefaultObject()->GetFName(), 0);
	ClassPackages = GetSavedExportClassChainPackages(ChildBlueprint->GetPackage(), ChildExports);
	TestTrue(TEXT("Own package excluded, parent package recorded"),
		ClassPackages.Num() == 1 && ClassPackages[0] == ParentPackageName);

	// A class in a package generated in memory, such as a Verse package, is skipped, and its ancestors still count.
	UPackage* ChildPackage = ChildBlueprint->GetPackage();
	const bool bChildWasNewlyCreated = ChildPackage->HasAnyPackageFlags(PKG_NewlyCreated);
	ChildPackage->SetPackageFlags(PKG_NewlyCreated);
	ClassPackages = GetSavedExportClassChainPackages(InstancePackage, Exports);
	if (!bChildWasNewlyCreated)
	{
		ChildPackage->ClearPackageFlags(PKG_NewlyCreated);
	}
	TestTrue(TEXT("In-memory class package skipped, parent package recorded"),
		ClassPackages.Num() == 1 && ClassPackages[0] == ParentPackageName);

	// Blueprint compile dependencies: the child's package depends on the parent's; a blueprint of a native class
	// declares nothing.
	FEditorCookHost Host;
	TArray<FCookDependency> ChildDependencies;
	Host.AddBlueprintCompileDependencies(ChildBlueprint->GetPackage(), ChildDependencies);
	TestTrue(TEXT("Child declares the parent package"),
		ChildDependencies.Contains(FCookDependency::Package(ParentPackageName)));
	TestFalse(TEXT("Child does not declare itself"),
		ChildDependencies.Contains(FCookDependency::Package(ChildPackageName)));
	TArray<FCookDependency> ParentDependencies;
	Host.AddBlueprintCompileDependencies(ParentBlueprint->GetPackage(), ParentDependencies);
	TestEqual(TEXT("Native parent declares nothing"), ParentDependencies.Num(), 0);

	// The declared dependencies come from the graphs, not from UBlueprint::CachedDependencies, which is left as it
	// was: a stale cache flagged up to date adds nothing, and an out-of-date cache is neither filled nor flagged.
	UBlueprint* StaleBlueprint = CreateTestBlueprint(TEXT("/Temp/CookPackageArtifactsTest/StaleBP"), TEXT("StaleBP"),
		AActor::StaticClass());
	if (TestNotNull(TEXT("Stale dependency blueprint"), StaleBlueprint))
	{
		const TSet<TWeakObjectPtr<UBlueprint>> SavedCachedDependencies = ChildBlueprint->CachedDependencies;
		const bool bSavedCachedDependenciesUpToDate = ChildBlueprint->bCachedDependenciesUpToDate;

		ChildBlueprint->CachedDependencies.Reset();
		ChildBlueprint->CachedDependencies.Add(MakeWeakObjectPtr(StaleBlueprint));
		ChildBlueprint->bCachedDependenciesUpToDate = true;
		TArray<FCookDependency> StaleCacheDependencies;
		Host.AddBlueprintCompileDependencies(ChildBlueprint->GetPackage(), StaleCacheDependencies);
		TestTrue(TEXT("A stale cache does not change the declared dependencies"),
			StaleCacheDependencies == ChildDependencies);
		TestTrue(TEXT("A stale cache is left as it was"), ChildBlueprint->CachedDependencies.Num() == 1
			&& ChildBlueprint->CachedDependencies.Contains(MakeWeakObjectPtr(StaleBlueprint)));

		ChildBlueprint->CachedDependencies.Reset();
		ChildBlueprint->bCachedDependenciesUpToDate = false;
		TArray<FCookDependency> OutOfDateCacheDependencies;
		Host.AddBlueprintCompileDependencies(ChildBlueprint->GetPackage(), OutOfDateCacheDependencies);
		TestTrue(TEXT("An out-of-date cache does not change the declared dependencies"),
			OutOfDateCacheDependencies == ChildDependencies);
		TestTrue(TEXT("An out-of-date cache is neither filled nor flagged"),
			ChildBlueprint->CachedDependencies.IsEmpty() && !ChildBlueprint->bCachedDependenciesUpToDate);

		ChildBlueprint->CachedDependencies = SavedCachedDependencies;
		ChildBlueprint->bCachedDependenciesUpToDate = bSavedCachedDependenciesUpToDate;
	}

	Instance->MarkAsGarbage();
	NativeInstance->MarkAsGarbage();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookPackageArtifactsLevelScriptBlueprintTest,
	"System.Core.Cooker.PackageArtifacts.LevelScriptBlueprintDependencies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCookPackageArtifactsLevelScriptBlueprintTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cook;
	using namespace UE::Cook::EditorCookHostTests;

	if (!GEditorKismetUtilsProvider)
	{
		AddError(TEXT("GEditorKismetUtilsProvider is unavailable."));
		return false;
	}

	// Unique names, so that a rerun in the same session does not replace the objects of the previous run.
	const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UBlueprint* ParentBlueprint = CreateTestBlueprint(
		*FString::Printf(TEXT("/Temp/CookPackageArtifactsTest/LevelScriptParentBP_%s"), *Suffix),
		TEXT("LevelScriptParentBP"), ALevelScriptActor::StaticClass());
	if (!ParentBlueprint || !ParentBlueprint->GeneratedClass)
	{
		AddError(TEXT("Could not create a blueprint of ALevelScriptActor."));
		return false;
	}
	const FName ParentPackageName = ParentBlueprint->GetPackage()->GetFName();

	// A map package: a world, its persistent level, and a level script blueprint outered to the level and named after
	// the package, as ULevel::GetLevelScriptBlueprint creates it.
	UPackage* MapPackage = CreatePackage(*FString::Printf(TEXT("/Temp/CookPackageArtifactsTest/Map_%s"), *Suffix));
	MapPackage->SetFlags(RF_Transient);
	const FName MapName(FPackageName::GetShortName(MapPackage->GetFName()));
	UWorld* World = NewObject<UWorld>(MapPackage, MapName);
	World->WorldType = EWorldType::Inactive;
	ULevel* Level = NewObject<ULevel>(World, TEXT("PersistentLevel"));
	World->PersistentLevel = Level;
	Level->OwningWorld = World;
	ULevelScriptBlueprint* LevelScriptBlueprint = Cast<ULevelScriptBlueprint>(
		GEditorKismetUtilsProvider->CreateBlueprint(ParentBlueprint->GeneratedClass, Level, MapName, BPTYPE_LevelScript,
			ULevelScriptBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass()));
	if (!LevelScriptBlueprint || !LevelScriptBlueprint->GeneratedClass)
	{
		AddError(TEXT("Could not create a level script blueprint."));
		return false;
	}
	LevelScriptBlueprint->ClearFlags(RF_Standalone);
	Level->LevelScriptBlueprint = LevelScriptBlueprint;

	// The level script blueprint is not a top-level object, but it is found and its compile dependencies are declared.
	TArray<UBlueprint*> Blueprints;
	GetPackageBlueprints(MapPackage, Blueprints);
	TestTrue(TEXT("The level script blueprint is the map's only blueprint"),
		Blueprints.Num() == 1 && Blueprints[0] == LevelScriptBlueprint);
	FEditorCookHost Host;
	TArray<FCookDependency> MapDependencies;
	Host.AddBlueprintCompileDependencies(MapPackage, MapDependencies);
	TestTrue(TEXT("The map declares the level script blueprint's parent package"),
		MapDependencies.Contains(FCookDependency::Package(ParentPackageName)));
	TestFalse(TEXT("The map does not declare itself"),
		MapDependencies.Contains(FCookDependency::Package(MapPackage->GetFName())));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
