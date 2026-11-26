// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cooker/EditorCookHost.h"

#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetData.h"
#include "Cooker/ODSCClientData.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/AssetManager.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Engine/WorldComposition.h"
#include "GameDelegates.h"
#include "MaterialShared.h"
#include "Materials/MaterialInterface.h"
#include "ObjectTools.h"
#include "PackageHelperFunctions.h"
#include "ShaderCompiler.h"
#include "ShaderStats.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"
#include "ThumbnailExternalCache.h"
#include "TickableEditorObject.h"
#include "UObject/ICookInfo.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"
#include "UnrealEdMisc.h"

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

IAssetRegistryGeneratorHost& FEditorCookHost::GetAssetRegistryGeneratorHost()
{
	return AssetRegistryGeneratorHost;
}

} // namespace UE::Cook
