// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Console commands that spawn clusters of SceneGraph mesh entities in three render modes side by side
// (legacy render impl, Mass per-entity proxies, Mass auto-ISM batching), one row per material scenario,
// so material correctness on the auto-ISM path can be compared visually in PIE.
// The scenarios cover multi-slot asset materials, override materials, a mixed-override cluster that must
// not merge into one batch, both usage-flag states - the InstancedStaticMeshes flag is what decides
// whether a mesh may batch at all - slots left at the Verse reflection default, which must render the
// asset's own materials rather than the default grid material, and mirrored copies of a one-sided mesh,
// which the auto-ISM path must not back-face cull.
// Editor builds only: the scenario materials and the two-slot mesh are authored transiently through the
// editor material pipeline, and the usage-flag behavior under test only differs in play sessions anyway.

#include "Misc/Build.h"

#if !UE_BUILD_SHIPPING && WITH_EDITOR

#include "Assets/AssetTypes.h"
#include "Camera/CameraActor.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Entity.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialEditorOnlyData.h"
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

// A null SlotMaterials entry leaves that slot untouched, so the asset's own material renders.
static verse::entity* SpawnParityEntity(
	TNotNull<verse::simulation_entity*> RootEntity,
	const FTransform& Transform,
	const FString& MeshAssetPath,
	TConstArrayView<verse::material*> SlotMaterials)
{
	// Constructed directly: CreateEntityNative adds the entity to its parent on the spot, which would run the whole lifecycle once with no components.
	verse::entity* Entity = NewObject<verse::entity>(RootEntity, NAME_None, RF_Transient);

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

	for (int32 SlotIndex = 0; SlotIndex < SlotMaterials.Num(); ++SlotIndex)
	{
		if (SlotMaterials[SlotIndex])
		{
			MeshComponent->SetMaterial(SlotMaterials[SlotIndex], SlotIndex);
		}
	}
	return Entity;
}

static void DestroyParityGrid(const bool bWorldTearingDown = false)
{
	if (UWorld* TimerWorld = GParityGrid.GridWorld.Get())
	{
		TimerWorld->GetTimerManager().ClearTimer(GParityGrid.ScreenshotTimerHandle);
		FlushDebugStrings(TimerWorld);
		FlushPersistentDebugLines(TimerWorld);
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

	// Okabe-Ito: separable under the common color vision deficiencies, with no red/green pair and nothing near cyan.
	// Every entry must also read as clearly not grey, which is what a dropped material looks like here.
	UMaterial* UnflaggedVermillion = BuildColoredMaterial(TEXT("SceneGraphParityUnflaggedVermillion"), FLinearColor::FromSRGBColor(FColor(0xD5, 0x5E, 0x00)), false);
	UMaterial* UnflaggedBlue = BuildColoredMaterial(TEXT("SceneGraphParityUnflaggedBlue"), FLinearColor::FromSRGBColor(FColor(0x00, 0x72, 0xB2)), false);
	UMaterial* UnflaggedGreen = BuildColoredMaterial(TEXT("SceneGraphParityUnflaggedGreen"), FLinearColor::FromSRGBColor(FColor(0x00, 0x9E, 0x73)), false);
	UMaterial* FlaggedYellow = BuildColoredMaterial(TEXT("SceneGraphParityFlaggedYellow"), FLinearColor::FromSRGBColor(FColor(0xF0, 0xE4, 0x42)), true);
	UMaterial* FlaggedPurple = BuildColoredMaterial(TEXT("SceneGraphParityFlaggedPurple"), FLinearColor::FromSRGBColor(FColor(0xAA, 0x33, 0x77)), true);
	UMaterial* FlaggedSkyBlue = BuildColoredMaterial(TEXT("SceneGraphParityFlaggedSkyBlue"), FLinearColor::FromSRGBColor(FColor(0x56, 0xB4, 0xE9)), true);
	UMaterial* FlaggedOrange = BuildColoredMaterial(TEXT("SceneGraphParityFlaggedOrange"), FLinearColor::FromSRGBColor(FColor(0xE6, 0x9F, 0x00)), true);

	UStaticMesh* UnflaggedTwoSlotMesh = BuildTwoSlotMesh(UnflaggedVermillion, UnflaggedBlue);
	UStaticMesh* FlaggedTwoSlotMesh = BuildTwoSlotMesh(FlaggedYellow, FlaggedPurple);

	const TArray<UObject*> AuthoredAssets = {UnflaggedVermillion, UnflaggedBlue, UnflaggedGreen, FlaggedYellow,
		FlaggedPurple, FlaggedSkyBlue, FlaggedOrange, UnflaggedTwoSlotMesh, FlaggedTwoSlotMesh};
	for (UObject* AuthoredAsset : AuthoredAssets)
	{
		GParityGrid.AuthoredAssets.Emplace(AuthoredAsset);
	}

	const FString EngineCubePath(TEXT("/Engine/BasicShapes/Cube.Cube"));

	struct FScenario
	{
		const TCHAR* Label;
		FString MeshAssetPath;
		// Per-entity override material on slot 0; cycles through the array so one scenario can mix overrides within a cluster.
		TArray<verse::material*> OverrideMaterials;
		// Per-slot materials applied to every entity of the cluster; takes precedence over OverrideMaterials.
		TArray<verse::material*> SlotMaterials;
		// Odd columns spawn mirrored (negative-determinant transform); cull mode must then follow the instance rather than the group.
		bool bMirrorOddEntities = false;
	};

	// The two-slot scenarios exercise the classic instanced proxy (the transient mesh has no Nanite data);
	// the engine-cube scenarios exercise the Nanite material audit. Both swap in the default material when
	// the InstancedStaticMeshes usage flag is missing, so each appears in both flag states.
	TArray<FScenario> Scenarios;
	Scenarios.Add({TEXT("two-slot asset materials, no ISM flag (vermillion|blue)"), UnflaggedTwoSlotMesh->GetPathName(), {}});
	Scenarios.Add({TEXT("two-slot asset materials, ISM flag (yellow|purple)"), FlaggedTwoSlotMesh->GetPathName(), {}});
	Scenarios.Add({TEXT("override material, no ISM flag (green)"), EngineCubePath, {WrapMaterial(UnflaggedGreen)}});
	Scenarios.Add({TEXT("override material, ISM flag (sky blue)"), EngineCubePath, {WrapMaterial(FlaggedSkyBlue)}});
	Scenarios.Add({TEXT("mixed overrides, ISM flag (sky blue|orange, must stay two colors)"), EngineCubePath, {WrapMaterial(FlaggedSkyBlue), WrapMaterial(FlaggedOrange)}});

	// Verse mesh reflection defaults a slot field with no authored material to GetDefaultMaterial(MD_Surface).
	// The grid spawns native mesh_components, which carry no generated Verse fields, so that default is emulated
	// by assigning it explicitly - the value the impl also treats as unassigned.
	// The Mass rows must fall through to the asset's own materials; the legacy row is expected to stay grey and is
	// the one place the all-rows-match rule does not apply, because legacy honors the explicit assignment.
	// That divergence may be unreachable from real content: reflection only defaults to the grid material when the
	// asset slot is empty, and then both paths draw the default anyway, so confirm against real content before
	// reading the grey legacy row as a legacy-side bug.
	verse::material* ReflectionDefault = WrapMaterial(UMaterial::GetDefaultMaterial(MD_Surface));
	Scenarios.Add({TEXT("unassigned slot fields, ISM flag (must stay yellow|purple, grey means the defaults were promoted)"),
		FlaggedTwoSlotMesh->GetPathName(), {}, {ReflectionDefault, ReflectionDefault}});
	Scenarios.Add({TEXT("partial assignment, ISM flag (slot 0 override, slot 1 unassigned: must be sky blue|purple)"),
		FlaggedTwoSlotMesh->GetPathName(), {}, {WrapMaterial(FlaggedSkyBlue), ReflectionDefault}});

	// Cull mode is per draw: a legacy primitive reverses it from its own mirrored transform, while an auto-ISM group draws
	// with an identity transform and the mirror lives in the instance, so mirrored one-sided planes vanish from above
	// unless they batch into a reverse-culled group.
	const FString EnginePlanePath(TEXT("/Engine/BasicShapes/Plane.Plane"));
	Scenarios.Add({TEXT("mirrored copies of a one-sided plane, ISM flag (odd columns mirrored: every plane must show on every row)"),
		EnginePlanePath, {WrapMaterial(FlaggedSkyBlue)}, {}, /*bMirrorOddEntities*/true});

	struct FRenderMode
	{
		const TCHAR* Label;
		// Drawn in-world, where neighboring rows are only a few dozen pixels apart from the bird's-eye view.
		const TCHAR* ShortLabel;
		bool bMassRendering;
		bool bAutoISM;
	};
	const FRenderMode RenderModes[] =
	{
		{TEXT("legacy impl"), TEXT("legacy"), false, false},
		{TEXT("Mass per-entity"), TEXT("per-entity"), true, false},
		{TEXT("Mass auto-ISM"), TEXT("auto-ISM"), true, true},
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

	// A cluster runs along Y and successive mode/scenario rows step along X, so each cluster owns one horizontal
	// line under the top-down camera and an in-world label can sit beside it on that same line.
	// Labels trail off the right end of their row: debug strings are centered on their projected point and read
	// rightward, so anchoring past the last cube keeps them clear of the grid however wide a cluster gets.
	const double ClusterHalfWidth = (EntitiesPerCluster - 1) * ColumnSpacing * 0.5;
	const double ModeLabelOffset = ClusterHalfWidth + 2.0 * ColumnSpacing;
	// Clears the widest mode label, which is centered on ModeLabelOffset and reads rightward from there.
	const double ScenarioLabelOffset = ModeLabelOffset + 5.0 * ColumnSpacing;
	// Coplanar with the cubes (Z=0): the top-down perspective camera maps height to screen position off the nadir,
	// so only a coplanar label holds its row's screen height across every row.
	const double LabelHeight = 0.0;

	// The cubes and the white labels both sit over whatever the map puts underneath; a slab under the whole grid
	// keeps the contrast constant wherever the grid lands.
	const double RowSpan = (Scenarios.Num() - 1) * ScenarioRowSpacing + (UE_ARRAY_COUNT(RenderModes) - 1) * ModeRowSpacing;
	const double BackdropMargin = 300.0;
	const FVector BackdropCenter = GridOrigin + FVector(
		RowSpan * 0.5,
		(ScenarioLabelOffset - ClusterHalfWidth) * 0.5,
		-70.0);
	const FVector BackdropExtent(
		RowSpan * 0.5 + BackdropMargin,
		(ScenarioLabelOffset + ClusterHalfWidth) * 0.5 + BackdropMargin,
		5.0);
	DrawDebugSolidBox(World, BackdropCenter, BackdropExtent, FColor::Black, /*bPersistent*/true, /*LifeTime*/-1.0f);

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

			const double RowOffset = ScenarioIndex * ScenarioRowSpacing + ModeIndex * ModeRowSpacing;

			const FVector ModeLabelLocation = GridOrigin + FVector(RowOffset, ModeLabelOffset, LabelHeight);
			DrawDebugString(World, ModeLabelLocation, RenderMode.ShortLabel, /*TestBaseActor*/nullptr, FColor::White, /*Duration*/-1.0f);

			for (int32 EntityIndex = 0; EntityIndex < EntitiesPerCluster; ++EntityIndex)
			{
				const FVector Location = GridOrigin + FVector(
					RowOffset,
					(EntitiesPerCluster - 1) * ColumnSpacing * -0.5 + EntityIndex * ColumnSpacing,
					0.0);
				TArray<verse::material*, TInlineAllocator<2>> SlotMaterials;
				if (Scenario.SlotMaterials.Num())
				{
					SlotMaterials.Append(Scenario.SlotMaterials);
				}
				else if (Scenario.OverrideMaterials.Num())
				{
					SlotMaterials.Add(Scenario.OverrideMaterials[EntityIndex % Scenario.OverrideMaterials.Num()]);
				}

				const bool bOddEntity = (EntityIndex % 2) == 1;
				const FVector Scale = Scenario.bMirrorOddEntities && bOddEntity ? FVector(-1.0, 1.0, 1.0) : FVector::OneVector;
				if (verse::entity* Entity = SpawnParityEntity(RootEntity, FTransform(FRotator::ZeroRotator, Location, Scale), Scenario.MeshAssetPath, SlotMaterials))
				{
					GParityGrid.Entities.Add(Entity);
					++SpawnedCount;
				}
			}
		}
		// Only the index in-world; the full label is too wide to read at this scale and is logged below instead.
		const FVector ScenarioLabelLocation = GridOrigin + FVector(
			ScenarioIndex * ScenarioRowSpacing + ModeRowSpacing,
			ScenarioLabelOffset,
			LabelHeight);
		DrawDebugString(World, ScenarioLabelLocation, FString::Printf(TEXT("S%d"), ScenarioIndex), /*TestBaseActor*/nullptr, FColor::Yellow, /*Duration*/-1.0f);

		UE_LOGF(LogSceneGraphMaterialParityTest, Display, "Scenario S%d: %ls", ScenarioIndex, Scenario.Label);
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
	OutputDevice.Log(TEXT("Unassigned-slot scenarios are the exception to that rule: their Mass rows must show the asset's colors,")
		TEXT(" while the legacy row is expected to stay grey."));
	OutputDevice.Log(TEXT("Grey on a Mass row of an unassigned-slot scenario means default slot fields were promoted to overrides,")
		TEXT(" which is the failure those scenarios watch for."));
	OutputDevice.Log(TEXT("The mirrored-plane scenario must show every plane on every row: a missing odd plane on the auto-ISM row means the mirror was back-face culled."));

	// Delayed so the proxy builds and transient material shader compiles land first;
	// lets a headless -game run capture the grid without an external command-sequencing harness.
	if (!ScreenshotPath.IsEmpty())
	{
		// Bird's-eye framing: the grid is far larger than the ground-level view frustum can cover.
		const FVector GridCenter = GridOrigin + FVector((Scenarios.Num() - 1) * ScenarioRowSpacing * 0.5 + ModeRowSpacing, 0.0, 0.0);
		// The rows are the long axis and map to screen vertical, which is the narrower half of the viewport's field of view.
		const double CameraHeight = RowSpan * 1.25;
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
			// The labels are debug strings drawn through the HUD canvas, so the capture has to include the UI.
			FScreenshotRequest::RequestScreenshot(ScreenshotPath, /*bInShowUI*/true, /*bAddFilenameSuffix*/false);
		}), ScreenshotDelaySeconds, /*bLoop*/false);
	}
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdRunMaterialParityGrid(
	TEXT("SceneGraph.Mass.Test.MaterialParityGrid.Run"),
	TEXT("Spawns clusters of SceneGraph mesh entities per scenario (multi-slot asset materials, overrides, mixed overrides, slots left at the Verse")
	TEXT(" reflection default, with and without the InstancedStaticMeshes usage flag), each in three render modes")
	TEXT(" (legacy, Mass per-entity, Mass auto-ISM), for visual material-parity comparison. ")
	TEXT("Every row of a scenario must show the same colors. ")
	TEXT("Args: entities per cluster (default 8), screenshot file path (default none), screenshot delay in seconds (default 8). ")
	TEXT("Clean up with SceneGraph.Mass.Test.MaterialParityGrid.Destroy."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& OutputDevice)
	{
		World = ResolveParityGridWorld(World);
		const int32 EntitiesPerCluster = Args.Num() > 0 ? FMath::Clamp(FCString::Atoi(*Args[0]), MinEntitiesPerCluster, MaxEntitiesPerCluster) : 8;
		const FString ScreenshotPath = Args.Num() > 1 ? Args[1] : FString();
		const float ScreenshotDelaySeconds = Args.Num() > 2 ? FMath::Clamp(FCString::Atof(*Args[2]), 1.0f, 60.0f) : 8.0f;
		SpawnMaterialParityGrid(World, EntitiesPerCluster, ScreenshotPath, ScreenshotDelaySeconds, OutputDevice);
	}));

static FAutoConsoleCommand CmdDestroyMaterialParityGrid(
	TEXT("SceneGraph.Mass.Test.MaterialParityGrid.Destroy"),
	TEXT("Despawns the material parity grid entities and restores the SceneGraph rendering console variables."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		DestroyParityGrid();
	}));

} // namespace UE::SceneGraphDebug

#endif // !UE_BUILD_SHIPPING && WITH_EDITOR
