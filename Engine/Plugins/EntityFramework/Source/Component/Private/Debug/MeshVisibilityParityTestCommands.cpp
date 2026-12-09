// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Console commands that spawn cubes in two render modes side by side (legacy render impl, Mass per-entity proxies),
// one row per visibility case, so the handling of Visible, hidden in game and cast hidden shadow can be compared
// visually in PIE.
// A cube that is not drawn but casts a hidden shadow reads as a shadow on the floor with no cube above it.
// The two impls decide differently whether such a mesh gets a render proxy at all, so some rows are expected to differ;
// the log states the expectation of every case.
// Editor builds only, like the material parity grid.

#include "Misc/Build.h"

#if !UE_BUILD_SHIPPING && WITH_EDITOR

#include "Assets/AssetTypes.h"
#include "Camera/CameraActor.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Entity.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "MeshEntityComponent.h"
#include "Misc/CoreDelegates.h"
#include "SceneGraphMassCVarNames.h"
#include "SimulationEntity.h"
#include "TimerManager.h"
#include "TransformEntityComponent.h"
#include "UnrealClient.h"
#include "UObject/Package.h"

DEFINE_LOG_CATEGORY_STATIC(LogSceneGraphVisibilityParityTest, Log, All);

namespace UE::SceneGraphDebug
{

enum class EVisibilityToggle : uint8
{
	None,
	// Applied to every entity of the scenario after the delay, through the mesh_component setters that run once the entity is in the world.
	SetVisible,
	SetInvisible,
	SetHiddenInGame,
	SetShownInGame,
};

struct FVisibilityScenario
{
	const TCHAR* Label;
	const TCHAR* Expectation;
	bool bVisible;
	bool bHiddenInGame;
	bool bCastHiddenShadow;
	EVisibilityToggle Toggle;
};

struct FVisibilityParityGrid
{
	TArray<TWeakObjectPtr<verse::entity>> Entities;
	TWeakObjectPtr<ACameraActor> ScreenshotCamera;
	FTimerHandle ToggleTimerHandle;
	FTimerHandle ScreenshotTimerHandle;
	TWeakObjectPtr<UWorld> GridWorld;
	FDelegateHandle WorldCleanupHandle;
	bool bSavedMassRenderingEnabled = false;
	bool bSavedMassAutoISMRenderingEnabled = false;
	bool bActive = false;
};

static FVisibilityParityGrid GVisibilityGrid;

static constexpr double VisibilityGridDistanceFromViewer = 1200.0;
static constexpr double VisibilityColumnSpacing = 400.0;
static constexpr double VisibilityRowSpacing = 400.0;
static constexpr double VisibilityCubeHeight = 120.0;
static constexpr double VisibilityFloorHeight = -60.0;

static const TCHAR* const VisibilityCubePath = TEXT("/Engine/BasicShapes/Cube.Cube");

static const FVisibilityScenario VisibilityScenarios[] =
{
	{TEXT("visible control"), TEXT("cube and shadow on every row"), true, false, false, EVisibilityToggle::None},
	{TEXT("Visible false, cast hidden shadow"), TEXT("legacy: shadow only; Mass: nothing (no proxy is built for an invisible mesh)"), false, false, true, EVisibilityToggle::None},
	{TEXT("hidden in game, cast hidden shadow"), TEXT("shadow only on every row"), true, true, true, EVisibilityToggle::None},
	{TEXT("hidden in game, no hidden shadow"), TEXT("nothing on every row"), true, true, false, EVisibilityToggle::None},
	{TEXT("Visible false at spawn, Visible set true after the delay"), TEXT("nothing, then cube and shadow on every row"), false, false, false, EVisibilityToggle::SetVisible},
	{TEXT("visible at spawn, cast hidden shadow, Visible set false after the delay"), TEXT("cube and shadow, then legacy: shadow only; Mass: nothing"), true, false, true, EVisibilityToggle::SetInvisible},
	{TEXT("hidden in game at spawn, shown after the delay"), TEXT("nothing, then cube and shadow on every row"), true, true, false, EVisibilityToggle::SetShownInGame},
	{TEXT("visible at spawn, cast hidden shadow, hidden in game after the delay"), TEXT("cube and shadow, then shadow only on every row"), true, false, true, EVisibilityToggle::SetHiddenInGame},
};

struct FVisibilityRenderMode
{
	const TCHAR* Label;
	bool bMassRendering;
};

static const FVisibilityRenderMode VisibilityRenderModes[] =
{
	{TEXT("legacy"), false},
	{TEXT("Mass per-entity"), true},
};

// Properties are set before the entity joins the world, so the spawn state goes through the initial render state decision of each impl;
// the setters that run afterwards exercise the property change path instead.
static verse::entity* SpawnVisibilityEntity(
	TNotNull<verse::simulation_entity*> RootEntity,
	const FTransform& Transform,
	const bool bVisible,
	const bool bHiddenInGame,
	const bool bCastHiddenShadow,
	verse::mesh_component*& OutMeshComponent)
{
	// Constructed directly: CreateEntityNative adds the entity to its parent on the spot, which would run the whole lifecycle once with no components.
	verse::entity* Entity = NewObject<verse::entity>(RootEntity, NAME_None, RF_Transient);

	verse::transform_component* TransformComponent = Entity->GetOrCreateComponentByType<verse::transform_component>();
	TransformComponent->SetGlobalFTransform(Transform);

	verse::mesh_component* MeshComponent = Entity->GetOrCreateComponentByType<verse::mesh_component>();
	verse::mesh* MeshAsset = NewObject<verse::mesh>(MeshComponent, NAME_None, RF_Transient);
	MeshAsset->SetAssetPath(VisibilityCubePath);
	MeshComponent->Mesh.Init(MeshAsset, MeshComponent);
	MeshComponent->SetIsVisible(Eaccessor{}, bVisible);
	MeshComponent->SetHiddenInGame(bHiddenInGame);
	MeshComponent->SetCastHiddenShadow(bCastHiddenShadow);

	if (!RootEntity->AddEntitiesNative({Entity}))
	{
		return nullptr;
	}

	OutMeshComponent = MeshComponent;
	return Entity;
}

static void ApplyVisibilityToggle(verse::mesh_component& MeshComponent, const EVisibilityToggle Toggle)
{
	switch (Toggle)
	{
	case EVisibilityToggle::SetVisible:
		MeshComponent.SetIsVisible(Eaccessor{}, true);
		break;
	case EVisibilityToggle::SetInvisible:
		MeshComponent.SetIsVisible(Eaccessor{}, false);
		break;
	case EVisibilityToggle::SetHiddenInGame:
		MeshComponent.SetHiddenInGame(true);
		break;
	case EVisibilityToggle::SetShownInGame:
		MeshComponent.SetHiddenInGame(false);
		break;
	case EVisibilityToggle::None:
		break;
	}
}

static void DestroyVisibilityGrid(const bool bWorldTearingDown = false)
{
	if (UWorld* TimerWorld = GVisibilityGrid.GridWorld.Get())
	{
		TimerWorld->GetTimerManager().ClearTimer(GVisibilityGrid.ToggleTimerHandle);
		TimerWorld->GetTimerManager().ClearTimer(GVisibilityGrid.ScreenshotTimerHandle);
		FlushDebugStrings(TimerWorld);
		FlushPersistentDebugLines(TimerWorld);
	}

	if (GVisibilityGrid.WorldCleanupHandle.IsValid())
	{
		FWorldDelegates::OnPostWorldCleanup.Remove(GVisibilityGrid.WorldCleanupHandle);
		GVisibilityGrid.WorldCleanupHandle.Reset();
	}
	GVisibilityGrid.GridWorld.Reset();

	// During world cleanup the subsystems are partially deinitialized and the world destroys its entities itself, so only drop the references.
	if (!bWorldTearingDown)
	{
		for (const TWeakObjectPtr<verse::entity>& Entity : GVisibilityGrid.Entities)
		{
			if (verse::entity* Live = Entity.Get())
			{
				Live->RemoveFromParentNative();
			}
		}
		if (ACameraActor* Camera = GVisibilityGrid.ScreenshotCamera.Get())
		{
			Camera->Destroy();
		}
	}
	GVisibilityGrid.Entities.Reset();
	GVisibilityGrid.ScreenshotCamera.Reset();

	if (GVisibilityGrid.bActive)
	{
		if (IConsoleVariable* MassRendering = IConsoleManager::Get().FindConsoleVariable(UE::SceneGraphConfig::MassRenderingEnabledCVarName))
		{
			MassRendering->SetWithCurrentPriority(GVisibilityGrid.bSavedMassRenderingEnabled);
		}
		if (IConsoleVariable* AutoISM = IConsoleManager::Get().FindConsoleVariable(UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName))
		{
			AutoISM->SetWithCurrentPriority(GVisibilityGrid.bSavedMassAutoISMRenderingEnabled);
		}
		GVisibilityGrid.bActive = false;
	}
}

// Console surfaces bound to the editor world route that world into the command; retarget to the running play world so the command works from any console.
static UWorld* ResolveVisibilityGridWorld(UWorld* World)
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

static void SpawnVisibilityParityGrid(UWorld* World, const FString& ScreenshotPath, const float ToggleDelaySeconds, FOutputDevice& OutputDevice)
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

	DestroyVisibilityGrid();

	GVisibilityGrid.bSavedMassRenderingEnabled = MassRendering->GetBool();
	GVisibilityGrid.bSavedMassAutoISMRenderingEnabled = AutoISM->GetBool();
	GVisibilityGrid.bActive = true;

	// Stopping PIE without running the destroy command must not leak the CVar overrides into the rest of the session.
	GVisibilityGrid.GridWorld = World;
	GVisibilityGrid.WorldCleanupHandle = FWorldDelegates::OnPostWorldCleanup.AddLambda([](UWorld* CleanedUpWorld, bool, bool)
	{
		if (CleanedUpWorld && CleanedUpWorld == GVisibilityGrid.GridWorld.Get())
		{
			DestroyVisibilityGrid(/*bWorldTearingDown*/true);
		}
	});

	FVector GridOrigin = FVector::ZeroVector;
	if (APlayerController* PlayerController = World->GetFirstPlayerController())
	{
		FVector ViewLocation;
		FRotator ViewRotation;
		PlayerController->GetPlayerViewPoint(ViewLocation, ViewRotation);
		GridOrigin = ViewLocation + ViewRotation.Vector() * VisibilityGridDistanceFromViewer;
	}

	const int32 ScenarioCount = UE_ARRAY_COUNT(VisibilityScenarios);
	const int32 ModeCount = UE_ARRAY_COUNT(VisibilityRenderModes);
	const double GridDepth = (ScenarioCount - 1) * VisibilityRowSpacing;
	const double GridWidth = (ModeCount - 1) * VisibilityColumnSpacing;

	// The floor is one flattened cube spawned through the legacy impl, so it is identical wherever the CVars sit afterwards;
	// it only exists to catch the shadows, and the engine cube is 100 units on a side.
	const double FloorMargin = 600.0;
	MassRendering->SetWithCurrentPriority(false);
	AutoISM->SetWithCurrentPriority(false);
	{
		const FVector FloorCenter = GridOrigin + FVector(GridDepth * 0.5, 0.0, VisibilityFloorHeight);
		const FVector FloorScale((GridDepth + 2.0 * FloorMargin) / 100.0, (GridWidth + 2.0 * FloorMargin) / 100.0, 0.2);
		verse::mesh_component* FloorMeshComponent = nullptr;
		if (verse::entity* Floor = SpawnVisibilityEntity(RootEntity, FTransform(FRotator::ZeroRotator, FloorCenter, FloorScale), true, false, false, FloorMeshComponent))
		{
			GVisibilityGrid.Entities.Add(Floor);
		}
	}

	TArray<TArray<TWeakObjectPtr<verse::mesh_component>>> ToggledComponents;
	ToggledComponents.SetNum(ScenarioCount);

	// The render impl is selected at component initialization from the CVars, so each cell flips them before spawning.
	int32 SpawnedCount = 0;
	for (int32 ScenarioIndex = 0; ScenarioIndex < ScenarioCount; ++ScenarioIndex)
	{
		const FVisibilityScenario& Scenario = VisibilityScenarios[ScenarioIndex];
		for (int32 ModeIndex = 0; ModeIndex < ModeCount; ++ModeIndex)
		{
			MassRendering->SetWithCurrentPriority(VisibilityRenderModes[ModeIndex].bMassRendering);
			AutoISM->SetWithCurrentPriority(false);

			const FVector Location = GridOrigin + FVector(ScenarioIndex * VisibilityRowSpacing, GridWidth * -0.5 + ModeIndex * VisibilityColumnSpacing, VisibilityCubeHeight);
			verse::mesh_component* MeshComponent = nullptr;
			if (verse::entity* Entity = SpawnVisibilityEntity(RootEntity, FTransform(Location), Scenario.bVisible, Scenario.bHiddenInGame, Scenario.bCastHiddenShadow, MeshComponent))
			{
				GVisibilityGrid.Entities.Add(Entity);
				ToggledComponents[ScenarioIndex].Add(MeshComponent);
				++SpawnedCount;
			}
		}

		// The mode labels are drawn once above the first row; the scenario index sits beside every row.
		const FVector ScenarioLabelLocation = GridOrigin + FVector(ScenarioIndex * VisibilityRowSpacing, GridWidth * 0.5 + 2.0 * VisibilityColumnSpacing, 0.0);
		DrawDebugString(World, ScenarioLabelLocation, FString::Printf(TEXT("S%d"), ScenarioIndex), /*TestBaseActor*/nullptr, FColor::Yellow, /*Duration*/-1.0f);
		UE_LOGF(LogSceneGraphVisibilityParityTest, Display, "Scenario S%d: %ls. Expected: %ls.", ScenarioIndex, Scenario.Label, Scenario.Expectation);
	}
	for (int32 ModeIndex = 0; ModeIndex < ModeCount; ++ModeIndex)
	{
		const FVector ModeLabelLocation = GridOrigin + FVector(-VisibilityRowSpacing, GridWidth * -0.5 + ModeIndex * VisibilityColumnSpacing, 0.0);
		DrawDebugString(World, ModeLabelLocation, VisibilityRenderModes[ModeIndex].Label, /*TestBaseActor*/nullptr, FColor::White, /*Duration*/-1.0f);
	}

	MassRendering->SetWithCurrentPriority(GVisibilityGrid.bSavedMassRenderingEnabled);
	AutoISM->SetWithCurrentPriority(GVisibilityGrid.bSavedMassAutoISMRenderingEnabled);

	if (SpawnedCount == 0)
	{
		// This invocation latched the CVar overrides and cleanup delegate above; release them rather than leaving the session overridden with no grid.
		DestroyVisibilityGrid();
		OutputDevice.Log(TEXT("No entities could be spawned; the grid state was released."));
		return;
	}

	World->GetTimerManager().SetTimer(GVisibilityGrid.ToggleTimerHandle, FTimerDelegate::CreateLambda([ToggledComponents = MoveTemp(ToggledComponents)]()
	{
		for (int32 ScenarioIndex = 0; ScenarioIndex < ToggledComponents.Num(); ++ScenarioIndex)
		{
			for (const TWeakObjectPtr<verse::mesh_component>& MeshComponent : ToggledComponents[ScenarioIndex])
			{
				if (verse::mesh_component* Live = MeshComponent.Get())
				{
					ApplyVisibilityToggle(*Live, VisibilityScenarios[ScenarioIndex].Toggle);
				}
			}
		}
		UE_LOGF(LogSceneGraphVisibilityParityTest, Display, "Applied the delayed visibility toggles.");
	}), ToggleDelaySeconds, /*bLoop*/false);

	OutputDevice.Logf(TEXT("Spawned %d entities: %d scenarios, each as two columns (left to right: legacy impl, Mass per-entity)."), SpawnedCount, ScenarioCount);
	OutputDevice.Logf(TEXT("Scenarios S4 to S7 change state after %.0f seconds. Each scenario logs its expected result."), ToggleDelaySeconds);
	OutputDevice.Log(TEXT("Shadows need a light in the map; a hidden shadow caster reads as a shadow on the floor with no cube above it."));

	// Delayed so the proxy builds land first and the toggles have been applied; lets a headless -game run capture the grid without an external harness.
	if (!ScreenshotPath.IsEmpty())
	{
		const FVector GridCenter = GridOrigin + FVector(GridDepth * 0.5, 0.0, 0.0);
		const double CameraHeight = FMath::Max(GridDepth, GridWidth) * 1.25 + 600.0;
		if (ACameraActor* Camera = World->SpawnActor<ACameraActor>(GridCenter + FVector(0.0, 0.0, CameraHeight), FRotator(-90.0f, 0.0f, 0.0f)))
		{
			GVisibilityGrid.ScreenshotCamera = Camera;
			if (APlayerController* PlayerController = World->GetFirstPlayerController())
			{
				PlayerController->SetViewTarget(Camera);
			}
		}

		World->GetTimerManager().SetTimer(GVisibilityGrid.ScreenshotTimerHandle, FTimerDelegate::CreateLambda([ScreenshotPath]()
		{
			// The labels are debug strings drawn through the HUD canvas, so the capture has to include the UI.
			FScreenshotRequest::RequestScreenshot(ScreenshotPath, /*bInShowUI*/true, /*bAddFilenameSuffix*/false);
		}), ToggleDelaySeconds + 6.0f, /*bLoop*/false);
	}
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdRunVisibilityParityGrid(
	TEXT("SceneGraph.Mass.Test.VisibilityParityGrid.Run"),
	TEXT("Spawns cubes per visibility case (Visible false, hidden in game, cast hidden shadow, and delayed toggles of each), ")
	TEXT("each in two render modes (legacy, Mass per-entity), over a floor that receives the shadows. ")
	TEXT("Each case logs the expected result per mode. ")
	TEXT("Args: screenshot file path (default none), seconds before the delayed toggles (default 6). ")
	TEXT("Clean up with SceneGraph.Mass.Test.VisibilityParityGrid.Destroy."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& OutputDevice)
	{
		World = ResolveVisibilityGridWorld(World);
		const FString ScreenshotPath = Args.Num() > 0 ? Args[0] : FString();
		const float ToggleDelaySeconds = Args.Num() > 1 ? FMath::Clamp(FCString::Atof(*Args[1]), 1.0f, 60.0f) : 6.0f;
		SpawnVisibilityParityGrid(World, ScreenshotPath, ToggleDelaySeconds, OutputDevice);
	}));

static FAutoConsoleCommand CmdDestroyVisibilityParityGrid(
	TEXT("SceneGraph.Mass.Test.VisibilityParityGrid.Destroy"),
	TEXT("Despawns the visibility parity grid entities and restores the SceneGraph rendering console variables."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		DestroyVisibilityGrid();
	}));

} // namespace UE::SceneGraphDebug

#endif // !UE_BUILD_SHIPPING && WITH_EDITOR
