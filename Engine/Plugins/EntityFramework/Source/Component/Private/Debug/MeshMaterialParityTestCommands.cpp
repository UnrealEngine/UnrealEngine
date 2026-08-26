// Copyright Epic Games, Inc. All Rights Reserved.

// Console commands that spawn clusters of SceneGraph mesh entities in three render modes side by side
// (legacy render impl, Mass per-entity proxies, Mass auto-ISM batching), one row per material scenario,
// so material correctness on the auto-ISM path can be compared visually in PIE.
// The scenarios cover multi-slot asset materials, override materials, a mixed-override cluster that must
// not merge into one batch, and both usage-flag states - the InstancedStaticMeshes flag is what decides
// whether a mesh may batch at all.
// Editor builds only: the scenario materials and the two-slot mesh are authored transiently through the
// editor material pipeline, and the usage-flag behavior under test only differs in play sessions anyway.

#include "Misc/Build.h"

#if !UE_BUILD_SHIPPING && WITH_EDITOR

#include "Assets/AssetTypes.h"
#include "Camera/CameraActor.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Entity.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInterface.h"
#include "MeshEntityComponent.h"
#include "Misc/CoreDelegates.h"
#include "SceneGraphMassCVarNames.h"
#include "SimulationEntity.h"
#include "StaticMeshDescription.h"
#include "TimerManager.h"
#include "TransformEntityComponent.h"
#include "UnrealClient.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogSceneGraphMaterialParityTest, Log, All);

namespace UE::SceneGraphDebug
{

struct FMaterialParityTestGrid
{
	TArray<TWeakObjectPtr<verse::entity>> Entities;
	TArray<TStrongObjectPtr<UObject>> AuthoredAssets;
	TWeakObjectPtr<ACameraActor> ScreenshotCamera;
	FTimerHandle ScreenshotTimerHandle;
	TWeakObjectPtr<UWorld> GridWorld;
	FDelegateHandle WorldCleanupHandle;
	bool bSavedMassRenderingEnabled = false;
	bool bSavedMassAutoISMRenderingEnabled = true;
	bool bActive = false;
};

static FMaterialParityTestGrid GParityGrid;

static constexpr int32 MinEntitiesPerCluster = 2;
static constexpr int32 MaxEntitiesPerCluster = 64;
static constexpr double ParityGridDistanceFromViewer = 1200.0;

// One authored material per scenario color; the ISM usage flag is the experiment variable, so the Nanite
// flag is always set - the engine cube renders through Nanite and would otherwise differ for both flag states.
static UMaterial* BuildColoredMaterial(const TCHAR* BaseName, const FLinearColor& Color, const bool bUsableWithInstancedStaticMeshes)
{
	UMaterial* Material = NewObject<UMaterial>(
		GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), BaseName),
		RF_Transient);

	UMaterialExpressionVectorParameter* ColorParameter = NewObject<UMaterialExpressionVectorParameter>(Material);
	ColorParameter->ParameterName = TEXT("Color");
	ColorParameter->DefaultValue = Color;

	UMaterialEditorOnlyData* EditorOnly = Material->GetEditorOnlyData();
	EditorOnly->ExpressionCollection.Expressions.Add(ColorParameter);
	EditorOnly->BaseColor.Connect(0, ColorParameter);

	Material->SetUsageByFlag(MATUSAGE_Nanite, true);
	Material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, bUsableWithInstancedStaticMeshes);

	Material->PostEditChange();
	return Material;
}

// A transient mesh with two material slots, shaped as two side-by-side cubes so both slots are visible from
// any angle. Multi-slot coverage matters because a batched proxy resolves every section through the same
// slot list, and a single-slot mesh would hide per-slot mistakes.
static UStaticMesh* BuildTwoSlotMesh(UMaterialInterface* SlotAMaterial, UMaterialInterface* SlotBMaterial)
{
	UStaticMeshDescription* MeshDescription = NewObject<UStaticMeshDescription>(GetTransientPackage(), NAME_None, RF_Transient);
	MeshDescription->RegisterAttributes();

	const FName SlotAName("SlotA");
	const FName SlotBName("SlotB");

	FPolygonID UnusedPolygonIDs[6];
	const FPolygonGroupID GroupA = MeshDescription->GetMeshDescription().CreatePolygonGroup();
	MeshDescription->SetPolygonGroupMaterialSlotName(GroupA, SlotAName);
	MeshDescription->CreateCube(FVector::ZeroVector, FVector(50.0), GroupA,
		UnusedPolygonIDs[0], UnusedPolygonIDs[1], UnusedPolygonIDs[2], UnusedPolygonIDs[3], UnusedPolygonIDs[4], UnusedPolygonIDs[5]);

	// CreateCube scales its Center into the corner positions instead of offsetting them, so a non-zero
	// center produces degenerate nested boxes; author both cubes at the origin and shift the first aside by hand.
	TVertexAttributesRef<FVector3f> Positions = MeshDescription->GetVertexPositions();
	for (const FVertexID VertexID : MeshDescription->GetMeshDescription().Vertices().GetElementIDs())
	{
		Positions[VertexID] += FVector3f(0.0f, -110.0f, 0.0f);
	}

	const FPolygonGroupID GroupB = MeshDescription->GetMeshDescription().CreatePolygonGroup();
	MeshDescription->SetPolygonGroupMaterialSlotName(GroupB, SlotBName);
	MeshDescription->CreateCube(FVector::ZeroVector, FVector(50.0), GroupB,
		UnusedPolygonIDs[0], UnusedPolygonIDs[1], UnusedPolygonIDs[2], UnusedPolygonIDs[3], UnusedPolygonIDs[4], UnusedPolygonIDs[5]);

	UStaticMesh* StaticMesh = NewObject<UStaticMesh>(
		GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UStaticMesh::StaticClass(), TEXT("SceneGraphParityTwoSlotMesh")),
		RF_Transient);
	StaticMesh->SetStaticMaterials({FStaticMaterial(SlotAMaterial, SlotAName), FStaticMaterial(SlotBMaterial, SlotBName)});
	StaticMesh->BuildFromStaticMeshDescriptions({MeshDescription});
	return StaticMesh;
}

static verse::material* WrapMaterial(TNotNull<UMaterialInterface*> Material)
{
	verse::material* Wrapper = NewObject<verse::material>(GetTransientPackage(), NAME_None, RF_Transient);
	Wrapper->SetAssetPath(Material->GetPathName());
	GParityGrid.AuthoredAssets.Emplace(Wrapper);
	return Wrapper;
}

static verse::entity* SpawnParityEntity(
	TNotNull<verse::simulation_entity*> RootEntity,
	const FTransform& Transform,
	const FString& MeshAssetPath,
	verse::material* OverrideMaterial)
{
	verse::entity* Entity = RootEntity->CreateEntityNative<verse::entity>();
	if (!Entity || !Entity->RemoveFromParentNative())
	{
		return nullptr;
	}

	verse::transform_component* TransformComponent = Entity->GetOrCreateComponentByType<verse::transform_component>();
	TransformComponent->SetGlobalFTransform(Transform);

	verse::mesh_component* MeshComponent = Entity->GetOrCreateComponentByType<verse::mesh_component>();
	verse::mesh* MeshAsset = NewObject<verse::mesh>(MeshComponent, NAME_None, RF_Transient);
	MeshAsset->SetAssetPath(*MeshAssetPath);
	MeshComponent->Mesh.Init(MeshAsset, MeshComponent);

	if (!RootEntity->AddEntitiesNative({Entity}))
	{
		return nullptr;
	}

	if (OverrideMaterial)
	{
		MeshComponent->SetMaterial(OverrideMaterial, 0);
	}
	return Entity;
}

static void DestroyParityGrid(const bool bWorldTearingDown = false)
{
	if (UWorld* TimerWorld = GParityGrid.GridWorld.Get())
	{
		TimerWorld->GetTimerManager().ClearTimer(GParityGrid.ScreenshotTimerHandle);
	}

	if (GParityGrid.WorldCleanupHandle.IsValid())
	{
		FWorldDelegates::OnPostWorldCleanup.Remove(GParityGrid.WorldCleanupHandle);
		GParityGrid.WorldCleanupHandle.Reset();
	}
	GParityGrid.GridWorld.Reset();

	// During world cleanup the subsystems are partially deinitialized and the world destroys its entities itself, so only drop the references.
	if (!bWorldTearingDown)
	{
		for (const TWeakObjectPtr<verse::entity>& Entity : GParityGrid.Entities)
		{
			if (verse::entity* Live = Entity.Get())
			{
				Live->RemoveFromParentNative();
			}
		}
		if (ACameraActor* Camera = GParityGrid.ScreenshotCamera.Get())
		{
			Camera->Destroy();
		}
	}
	GParityGrid.Entities.Reset();
	GParityGrid.AuthoredAssets.Reset();
	GParityGrid.ScreenshotCamera.Reset();

	if (GParityGrid.bActive)
	{
		if (IConsoleVariable* MassRendering = IConsoleManager::Get().FindConsoleVariable(UE::SceneGraphConfig::MassRenderingEnabledCVarName))
		{
			MassRendering->SetWithCurrentPriority(GParityGrid.bSavedMassRenderingEnabled);
		}
		if (IConsoleVariable* AutoISM = IConsoleManager::Get().FindConsoleVariable(UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName))
		{
			AutoISM->SetWithCurrentPriority(GParityGrid.bSavedMassAutoISMRenderingEnabled);
		}
		GParityGrid.bActive = false;
	}
}

// Console surfaces bound to the editor world route that world into the command; retarget to the running play world so the command works from any console.
static UWorld* ResolveParityGridWorld(UWorld* World)
{
	if (World && !World->IsGameWorld() && GEngine)
	{
		for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
		{
			if ((WorldContext.WorldType == EWorldType::PIE || WorldContext.WorldType == EWorldType::Game) && !WorldContext.RunAsDedicated && WorldContext.World())
			{
				return WorldContext.World();
			}
		}
	}
	return World;
}

static void SpawnMaterialParityGrid(UWorld* World, const int32 EntitiesPerCluster, const FString& ScreenshotPath, const float ScreenshotDelaySeconds, FOutputDevice& OutputDevice)
{
	if (!World || !World->IsGameWorld())
	{
		OutputDevice.Log(TEXT("Run this from a play-in-editor game world."));
		return;
	}

	verse::simulation_entity* RootEntity = ASimulationEntity::GetRootSimulationEntity(World);
	if (!RootEntity)
	{
		OutputDevice.Logf(TEXT("World '%s' has no root simulation entity."), *GetNameSafe(World));
		return;
	}

	IConsoleVariable* MassRendering = IConsoleManager::Get().FindConsoleVariable(UE::SceneGraphConfig::MassRenderingEnabledCVarName);
	IConsoleVariable* AutoISM = IConsoleManager::Get().FindConsoleVariable(UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName);
	if (!MassRendering || !AutoISM)
	{
		OutputDevice.Log(TEXT("SceneGraph rendering console variables are not available."));
		return;
	}

	DestroyParityGrid();

	GParityGrid.bSavedMassRenderingEnabled = MassRendering->GetBool();
	GParityGrid.bSavedMassAutoISMRenderingEnabled = AutoISM->GetBool();
	GParityGrid.bActive = true;

	// Stopping PIE without running the destroy command must not leak the CVar overrides into the rest of the session.
	GParityGrid.GridWorld = World;
	GParityGrid.WorldCleanupHandle = FWorldDelegates::OnPostWorldCleanup.AddLambda([](UWorld* CleanedUpWorld, bool, bool)
	{
		if (CleanedUpWorld && CleanedUpWorld == GParityGrid.GridWorld.Get())
		{
			DestroyParityGrid(/*bWorldTearingDown*/true);
		}
	});

	// Engine exit with an active grid must not leave the static strong pointers to be released after UObject teardown.
	static FDelegateHandle EnginePreExitHandle = FCoreDelegates::OnEnginePreExit.AddLambda([]()
	{
		DestroyParityGrid();
	});

	UMaterial* UnflaggedRed = BuildColoredMaterial(TEXT("SceneGraphParityUnflaggedRed"), FLinearColor::Red, false);
	UMaterial* UnflaggedGreen = BuildColoredMaterial(TEXT("SceneGraphParityUnflaggedGreen"), FLinearColor::Green, false);
	UMaterial* FlaggedBlue = BuildColoredMaterial(TEXT("SceneGraphParityFlaggedBlue"), FLinearColor::Blue, true);
	UMaterial* FlaggedYellow = BuildColoredMaterial(TEXT("SceneGraphParityFlaggedYellow"), FLinearColor::Yellow, true);
	UMaterial* UnflaggedMagenta = BuildColoredMaterial(TEXT("SceneGraphParityUnflaggedMagenta"), FLinearColor(1.0f, 0.0f, 1.0f), false);
	UMaterial* FlaggedCyan = BuildColoredMaterial(TEXT("SceneGraphParityFlaggedCyan"), FLinearColor(0.0f, 1.0f, 1.0f), true);
	UMaterial* FlaggedOrange = BuildColoredMaterial(TEXT("SceneGraphParityFlaggedOrange"), FLinearColor(1.0f, 0.5f, 0.0f), true);

	UStaticMesh* UnflaggedTwoSlotMesh = BuildTwoSlotMesh(UnflaggedRed, UnflaggedGreen);
	UStaticMesh* FlaggedTwoSlotMesh = BuildTwoSlotMesh(FlaggedBlue, FlaggedYellow);

	const TArray<UObject*> AuthoredAssets = {UnflaggedRed, UnflaggedGreen, FlaggedBlue, FlaggedYellow,
		UnflaggedMagenta, FlaggedCyan, FlaggedOrange, UnflaggedTwoSlotMesh, FlaggedTwoSlotMesh};
	for (UObject* AuthoredAsset : AuthoredAssets)
	{
		GParityGrid.AuthoredAssets.Emplace(AuthoredAsset);
	}

	const FString EngineCubePath(TEXT("/Engine/BasicShapes/Cube.Cube"));

	struct FScenario
	{
		const TCHAR* Label;
		FString MeshAssetPath;
		// Per-entity override material; cycles through the array so one scenario can mix overrides within a cluster.
		TArray<verse::material*> OverrideMaterials;
	};

	// The two-slot scenarios exercise the classic instanced proxy (the transient mesh has no Nanite data);
	// the engine-cube scenarios exercise the Nanite material audit. Both swap in the default material when
	// the InstancedStaticMeshes usage flag is missing, so each appears in both flag states.
	TArray<FScenario> Scenarios;
	Scenarios.Add({TEXT("two-slot asset materials, no ISM flag (red|green)"), UnflaggedTwoSlotMesh->GetPathName(), {}});
	Scenarios.Add({TEXT("two-slot asset materials, ISM flag (blue|yellow)"), FlaggedTwoSlotMesh->GetPathName(), {}});
	Scenarios.Add({TEXT("override material, no ISM flag (magenta)"), EngineCubePath, {WrapMaterial(UnflaggedMagenta)}});
	Scenarios.Add({TEXT("override material, ISM flag (cyan)"), EngineCubePath, {WrapMaterial(FlaggedCyan)}});
	Scenarios.Add({TEXT("mixed overrides, ISM flag (cyan|orange, must stay two colors)"), EngineCubePath, {WrapMaterial(FlaggedCyan), WrapMaterial(FlaggedOrange)}});

	struct FRenderMode
	{
		const TCHAR* Label;
		bool bMassRendering;
		bool bAutoISM;
	};
	const FRenderMode RenderModes[] =
	{
		{TEXT("legacy impl"), false, false},
		{TEXT("Mass per-entity"), true, false},
		{TEXT("Mass auto-ISM"), true, true},
	};

	FVector GridOrigin = FVector::ZeroVector;
	if (APlayerController* PlayerController = World->GetFirstPlayerController())
	{
		FVector ViewLocation;
		FRotator ViewRotation;
		PlayerController->GetPlayerViewPoint(ViewLocation, ViewRotation);
		GridOrigin = ViewLocation + ViewRotation.Vector() * ParityGridDistanceFromViewer;
	}

	const double ColumnSpacing = 250.0;
	const double ModeRowSpacing = 300.0;
	const double ScenarioRowSpacing = 3.0 * ModeRowSpacing + 200.0;

	// The render impl is selected at component initialization from the CVars, so each sub-row flips them before spawning.
	int32 SpawnedCount = 0;
	for (int32 ScenarioIndex = 0; ScenarioIndex < Scenarios.Num(); ++ScenarioIndex)
	{
		const FScenario& Scenario = Scenarios[ScenarioIndex];
		for (int32 ModeIndex = 0; ModeIndex < static_cast<int32>(UE_ARRAY_COUNT(RenderModes)); ++ModeIndex)
		{
			const FRenderMode& RenderMode = RenderModes[ModeIndex];
			MassRendering->SetWithCurrentPriority(RenderMode.bMassRendering);
			AutoISM->SetWithCurrentPriority(RenderMode.bAutoISM);

			for (int32 EntityIndex = 0; EntityIndex < EntitiesPerCluster; ++EntityIndex)
			{
				const FVector Location = GridOrigin + FVector(
					(EntitiesPerCluster - 1) * ColumnSpacing * -0.5 + EntityIndex * ColumnSpacing,
					ScenarioIndex * ScenarioRowSpacing + ModeIndex * ModeRowSpacing,
					0.0);
				verse::material* OverrideMaterial = Scenario.OverrideMaterials.Num() ? Scenario.OverrideMaterials[EntityIndex % Scenario.OverrideMaterials.Num()] : nullptr;
				if (verse::entity* Entity = SpawnParityEntity(RootEntity, FTransform(FRotator::ZeroRotator, Location), Scenario.MeshAssetPath, OverrideMaterial))
				{
					GParityGrid.Entities.Add(Entity);
					++SpawnedCount;
				}
			}
		}
		UE_LOGF(LogSceneGraphMaterialParityTest, Display, "Scenario %d: %ls", ScenarioIndex, Scenario.Label);
	}
	MassRendering->SetWithCurrentPriority(GParityGrid.bSavedMassRenderingEnabled);
	AutoISM->SetWithCurrentPriority(GParityGrid.bSavedMassAutoISMRenderingEnabled);

	if (SpawnedCount == 0)
	{
		// This invocation latched the CVar overrides and cleanup delegate above; release them rather than leaving the session overridden with no grid.
		DestroyParityGrid();
		OutputDevice.Log(TEXT("No entities could be spawned; the grid state was released."));
		return;
	}

	OutputDevice.Logf(TEXT("Spawned %d entities: %d scenarios, each as three rows (near to far: legacy impl, Mass per-entity, Mass auto-ISM)."), SpawnedCount, Scenarios.Num());
	OutputDevice.Log(TEXT("Pass: every row of a scenario shows the same colors. Grey on the auto-ISM row means the ISM path dropped the materials."));

	// Delayed so the proxy builds and transient material shader compiles land first;
	// lets a headless -game run capture the grid without an external command-sequencing harness.
	if (!ScreenshotPath.IsEmpty())
	{
		// Bird's-eye framing: the grid is far larger than the ground-level view frustum can cover.
		const FVector GridCenter = GridOrigin + FVector(0.0, (Scenarios.Num() - 1) * ScenarioRowSpacing * 0.5 + ModeRowSpacing, 0.0);
		const double CameraHeight = Scenarios.Num() * ScenarioRowSpacing;
		if (ACameraActor* Camera = World->SpawnActor<ACameraActor>(GridCenter + FVector(0.0, 0.0, CameraHeight), FRotator(-90.0f, 0.0f, 0.0f)))
		{
			GParityGrid.ScreenshotCamera = Camera;
			if (APlayerController* PlayerController = World->GetFirstPlayerController())
			{
				PlayerController->SetViewTarget(Camera);
			}
		}

		World->GetTimerManager().SetTimer(GParityGrid.ScreenshotTimerHandle, FTimerDelegate::CreateLambda([ScreenshotPath]()
		{
			FScreenshotRequest::RequestScreenshot(ScreenshotPath, /*bInShowUI*/false, /*bAddFilenameSuffix*/false);
		}), ScreenshotDelaySeconds, /*bLoop*/false);
	}
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdRunMaterialParityGrid(
	TEXT("SceneGraph.Mass.Rendering.RunMaterialParityGrid"),
	TEXT("Spawns clusters of SceneGraph mesh entities per material scenario (multi-slot asset materials, overrides, mixed overrides, with and without the")
	TEXT(" InstancedStaticMeshes usage flag), each in three render modes (legacy, Mass per-entity, Mass auto-ISM), for visual material-parity comparison. ")
	TEXT("Every row of a scenario must show the same colors. ")
	TEXT("Args: entities per cluster (default 8), screenshot file path (default none), screenshot delay in seconds (default 8). ")
	TEXT("Clean up with SceneGraph.Mass.Rendering.DestroyMaterialParityGrid."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& OutputDevice)
	{
		World = ResolveParityGridWorld(World);
		const int32 EntitiesPerCluster = Args.Num() > 0 ? FMath::Clamp(FCString::Atoi(*Args[0]), MinEntitiesPerCluster, MaxEntitiesPerCluster) : 8;
		const FString ScreenshotPath = Args.Num() > 1 ? Args[1] : FString();
		const float ScreenshotDelaySeconds = Args.Num() > 2 ? FMath::Clamp(FCString::Atof(*Args[2]), 1.0f, 60.0f) : 8.0f;
		SpawnMaterialParityGrid(World, EntitiesPerCluster, ScreenshotPath, ScreenshotDelaySeconds, OutputDevice);
	}));

static FAutoConsoleCommand CmdDestroyMaterialParityGrid(
	TEXT("SceneGraph.Mass.Rendering.DestroyMaterialParityGrid"),
	TEXT("Despawns the material parity grid entities and restores the SceneGraph rendering console variables."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		DestroyParityGrid();
	}));

} // namespace UE::SceneGraphDebug

#endif // !UE_BUILD_SHIPPING && WITH_EDITOR
