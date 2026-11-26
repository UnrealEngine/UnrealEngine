// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cooker/EditorCookHost.h"

#include "AssetCompilingManager.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Engine/WorldComposition.h"
#include "ShaderCompiler.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"
#include "TickableEditorObject.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace UE::Cook
{

static UEditorEngine& GetEditor()
{
	// Programs that build against the editor without a UEditorEngine (e.g. UnrealConsole) must not drive the cooker.
	checkf(GEditor, TEXT("The cook server requires a live UEditorEngine."));
	return *GEditor;
}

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

} // namespace UE::Cook
