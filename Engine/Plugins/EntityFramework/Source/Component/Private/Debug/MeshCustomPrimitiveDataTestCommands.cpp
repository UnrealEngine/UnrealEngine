// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Console commands that spawn a side-by-side grid of SceneGraph mesh entities (legacy render impl vs Mass impl)
// bound to a custom-primitive-data material, so the CPD bridge can be compared visually in PIE or a cooked client.
// Cooked builds cannot author the debug material, so they load one from the cook instead (pass a path, or set the GridMaterialPath cvar in the project config);
// color steps only show when that material reads custom primitive data slots 0-3, but the grid still exercises the full spawn/write/flush path.
// See SceneGraph.Mass.Test.CustomPrimitiveData.RunSequence.

#include "Misc/Build.h"

#if !UE_BUILD_SHIPPING

#include "Algo/AnyOf.h"
#include "Assets/AssetTypes.h"
#include "Debug/MeshCustomPrimitiveDataTestGrid.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Entity.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameters.h"
#if WITH_EDITOR
#include "Materials/Material.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#endif // WITH_EDITOR
#include "MeshEntityComponent.h"
#include "Misc/CoreDelegates.h"
#include "SceneGraphMassCVarNames.h"
#include "PlayerPrimitiveDataEntityComponent.h"
#include "SimulationEntity.h"
#include "TimerManager.h"
#include "TransformEntityComponent.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogSceneGraphCpdTest, Log, All);

namespace UE::SceneGraphDebug
{

struct FCustomPrimitiveDataTestGrid
{
	TArray<TWeakObjectPtr<verse::entity>> Entities;
	TStrongObjectPtr<UMaterialInterface> DebugMaterial;
	TStrongObjectPtr<verse::material> DebugMaterialWrapper;
	TWeakObjectPtr<UWorld> GridWorld;
	TWeakObjectPtr<UWorld> SequenceWorld;
	FTimerHandle SequenceTimerHandle;
	FDelegateHandle WorldCleanupHandle;
	int32 SequenceStep = 0;
	double SequenceStartSeconds = 0.0;
	bool bSavedMassRenderingEnabled = false;
	bool bSavedMassAutoISMRenderingEnabled = true;
	bool bActive = false;
};

static FCustomPrimitiveDataTestGrid GTestGrid;

// The engine ships no custom-primitive-data-reading material asset, so the cooked-build default comes from the project's config.
static FString GTestGridMaterialPath;
static FAutoConsoleVariableRef CVarTestGridMaterialPath(
	UE::SceneGraphConfig::MassTestCustomPrimitiveDataGridMaterialPathCVarName,
	GTestGridMaterialPath,
	TEXT("Project-configured default material for the CPD test grid when the command gets no material path argument.")
);

/** Custom primitive data slot the grid writes its color into, and the slot its material must bind. */
static constexpr int32 ColorPrimitiveDataIndex = 0;

static constexpr int32 MinEntitiesPerRow = 1;
static constexpr int32 MaxEntitiesPerRow = 64;
static constexpr float MinStepSeconds = 0.1f;
static constexpr float MaxStepSeconds = 30.0f;
static constexpr double GridDistanceFromViewer = 800.0;

bool ValidateTestGridMaterialContract(const UMaterialInterface& Material, FString& OutFailureReason)
{
	TArray<FString, TInlineAllocator<3>> Failures;

	TMap<FMaterialParameterInfo, FMaterialParameterMetadata> VectorParameters;
	Material.GetAllParametersOfType(EMaterialParameterType::Vector, VectorParameters);
	const bool bReadsColorSlot = Algo::AnyOf(VectorParameters, [](const TPair<FMaterialParameterInfo, FMaterialParameterMetadata>& Parameter)
		{
			return Parameter.Value.PrimitiveDataIndex == ColorPrimitiveDataIndex;
		});
	if (!bReadsColorSlot)
	{
		Failures.Add(FString::Printf(TEXT("no vector parameter is bound to custom primitive data slot %d"), ColorPrimitiveDataIndex));
	}

	// The grid renders the engine cube, which is Nanite, and its ISM row draws through instanced static meshes.
	if (!Material.GetUsageByFlag(MATUSAGE_Nanite))
	{
		Failures.Add(TEXT("the Nanite usage flag is not set"));
	}
	if (!Material.GetUsageByFlag(MATUSAGE_InstancedStaticMeshes))
	{
		Failures.Add(TEXT("the instanced static mesh usage flag is not set"));
	}

	OutFailureReason = FString::Join(Failures, TEXT("; "));
	return Failures.IsEmpty();
}

#if WITH_EDITOR
// A transient material whose base color reads custom primitive data slots 0-3, compiled through the editor-only material pipeline.
UMaterial* BuildCustomPrimitiveDataDebugMaterial()
{
	UMaterial* Material = NewObject<UMaterial>(
		GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("SceneGraphCpdDebugMaterial")),
		RF_Transient);

	UMaterialExpressionVectorParameter* ColorParameter = NewObject<UMaterialExpressionVectorParameter>(Material);
	ColorParameter->ParameterName = TEXT("CustomPrimitiveDataColor");
	ColorParameter->DefaultValue = FLinearColor(0.25f, 0.25f, 0.25f, 1.0f);
	ColorParameter->bUseCustomPrimitiveData = true;
	ColorParameter->PrimitiveDataIndex = ColorPrimitiveDataIndex;

	UMaterialEditorOnlyData* EditorOnly = Material->GetEditorOnlyData();
	EditorOnly->ExpressionCollection.Expressions.Add(ColorParameter);
	EditorOnly->BaseColor.Connect(0, ColorParameter);

	// Without these usage flags PIE silently swaps in the default material: the engine cube is Nanite, and the ISM-path row renders through instanced static meshes.
	Material->SetUsageByFlag(MATUSAGE_Nanite, true);
	Material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);

	Material->PostEditChange();
	return Material;
}
#endif // WITH_EDITOR

// Resolves the grid material: an explicit path wins, then the project-configured GridMaterialPath cvar;
// with neither, editor builds author the transient CPD debug material and cooked builds report how to provide one.
static UMaterialInterface* ResolveTestGridMaterial(const FString& MaterialPath, FOutputDevice& OutputDevice)
{
	FString PathToLoad = !MaterialPath.IsEmpty() ? MaterialPath : GTestGridMaterialPath;
	if (PathToLoad.IsEmpty())
	{
#if WITH_EDITOR
		return BuildCustomPrimitiveDataDebugMaterial();
#else
		OutputDevice.Log(TEXT("No grid material: pass a custom-primitive-data-reading material path,")
			TEXT(" or set SceneGraph.Mass.Test.CustomPrimitiveData.GridMaterialPath in the project config."));
		return nullptr;
#endif // WITH_EDITOR
	}

	UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, *PathToLoad);
	if (!Material)
	{
		OutputDevice.Logf(TEXT("Failed to load grid material '%s' - in a cooked build the asset must be part of the cook."), *PathToLoad);
	}
	return Material;
}

static verse::entity* SpawnGridEntity(
	TNotNull<verse::simulation_entity*> RootEntity,
	const FTransform& Transform,
	TNotNull<verse::material*> Material,
	const bool bMimicCustomPrimitiveDataUser)
{
	// Constructed directly: CreateEntityNative adds the entity to its parent on the spot, which would run the whole lifecycle once with no components.
	verse::entity* Entity = NewObject<verse::entity>(RootEntity, NAME_None, RF_Transient);

	verse::transform_component* TransformComponent = Entity->GetOrCreateComponentByType<verse::transform_component>();
	TransformComponent->SetGlobalFTransform(Transform);

	verse::mesh_component* MeshComponent = Entity->GetOrCreateComponentByType<verse::mesh_component>();
	verse::mesh* MeshAsset = NewObject<verse::mesh>(MeshComponent, NAME_None, RF_Transient);
	MeshAsset->SetAssetPath(TEXT("/Engine/BasicShapes/Cube.Cube"));
	MeshComponent->Mesh.Init(MeshAsset, MeshComponent);

	// Mimics a custom-primitive-data user the way the real per-player feature presents: the component is on the entity
	// before it enters the scene, so the Mass impl opts this mesh out of ISM batching and it renders its own colors.
	if (bMimicCustomPrimitiveDataUser)
	{
		Entity->GetOrCreateComponentByType<verse::player_primitive_data_component>();
	}

	if (!RootEntity->AddEntitiesNative({Entity}))
	{
		return nullptr;
	}

	MeshComponent->SetMaterial(Material, 0);
	return Entity;
}

// Spawns the two-row comparison grid; returns the number of entities spawned (0 = failure, already reported).
// bUseISMPath keeps Mass auto-ISM rendering on so the far row demonstrates the hybrid: batched entities stay gray, the mimic entity opts out and renders.
static int32 SpawnTestGrid(UWorld* World, int32 CountPerRow, bool bUseISMPath, const FString& MaterialPath, FOutputDevice& OutputDevice);

static void DestroyTestGrid(const bool bWorldTearingDown = false)
{
	if (GTestGrid.WorldCleanupHandle.IsValid())
	{
		FWorldDelegates::OnPostWorldCleanup.Remove(GTestGrid.WorldCleanupHandle);
		GTestGrid.WorldCleanupHandle.Reset();
	}
	GTestGrid.GridWorld.Reset();

	if (UWorld* SequenceWorld = GTestGrid.SequenceWorld.Get())
	{
		SequenceWorld->GetTimerManager().ClearTimer(GTestGrid.SequenceTimerHandle);
	}
	GTestGrid.SequenceWorld.Reset();
	GTestGrid.SequenceStep = 0;

	// During world cleanup the subsystems are partially deinitialized and the world destroys its entities itself, so only drop the references.
	if (!bWorldTearingDown)
	{
		for (const TWeakObjectPtr<verse::entity>& Entity : GTestGrid.Entities)
		{
			if (verse::entity* Live = Entity.Get())
			{
				Live->RemoveFromParentNative();
			}
		}
	}
	GTestGrid.Entities.Reset();
	GTestGrid.DebugMaterialWrapper.Reset();
	GTestGrid.DebugMaterial.Reset();

	if (GTestGrid.bActive)
	{
		if (IConsoleVariable* MassRendering = IConsoleManager::Get().FindConsoleVariable(UE::SceneGraphConfig::MassRenderingEnabledCVarName))
		{
			MassRendering->Set(GTestGrid.bSavedMassRenderingEnabled);
		}
		if (IConsoleVariable* AutoISM = IConsoleManager::Get().FindConsoleVariable(UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName))
		{
			AutoISM->Set(GTestGrid.bSavedMassAutoISMRenderingEnabled);
		}
		GTestGrid.bActive = false;
	}
}

// Console surfaces bound to the editor world route that world into the command; retarget to the running play world so the command works from any console.
// The caller must use the returned world for EVERYTHING it binds (spawn, timers, clocks), so retargeting happens once, at the command entry.
static UWorld* ResolveTestGridWorld(UWorld* World)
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

static int32 SpawnTestGrid(UWorld* World, const int32 CountPerRow, const bool bUseISMPath, const FString& MaterialPath, FOutputDevice& OutputDevice)
{
	if (!World || !World->IsGameWorld())
	{
		OutputDevice.Log(TEXT("Run this from a game world (PIE or a cooked client)."));
		return 0;
	}

	UMaterialInterface* GridMaterial = ResolveTestGridMaterial(MaterialPath, OutputDevice);
	if (!GridMaterial)
	{
		return 0;
	}

	// Not fatal: the grid still exercises the whole spawn/write/flush path, it just cannot show the result.
	FString MaterialContractFailure;
	if (!ValidateTestGridMaterialContract(*GridMaterial, MaterialContractFailure))
	{
		OutputDevice.Logf(ELogVerbosity::Warning, TEXT("Grid material '%s' cannot show the color steps: %s."), *GridMaterial->GetPathName(), *MaterialContractFailure);
	}

	verse::simulation_entity* RootEntity = ASimulationEntity::GetRootSimulationEntity(World);
	if (!RootEntity)
	{
		OutputDevice.Logf(TEXT("World '%s' has no root simulation entity."), *GetNameSafe(World));
		return 0;
	}

	IConsoleVariable* MassRendering = IConsoleManager::Get().FindConsoleVariable(UE::SceneGraphConfig::MassRenderingEnabledCVarName);
	IConsoleVariable* AutoISM = IConsoleManager::Get().FindConsoleVariable(UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName);
	if (!MassRendering || !AutoISM)
	{
		OutputDevice.Log(TEXT("SceneGraph rendering console variables are not available."));
		return 0;
	}

	DestroyTestGrid();

	GTestGrid.bSavedMassRenderingEnabled = MassRendering->GetBool();
	GTestGrid.bSavedMassAutoISMRenderingEnabled = AutoISM->GetBool();
	GTestGrid.bActive = true;

	// Stopping PIE without running the destroy command must not leak the CVar overrides into the rest of the session.
	GTestGrid.GridWorld = World;
	GTestGrid.WorldCleanupHandle = FWorldDelegates::OnPostWorldCleanup.AddLambda([](UWorld* CleanedUpWorld, bool, bool)
	{
		if (CleanedUpWorld && CleanedUpWorld == GTestGrid.GridWorld.Get())
		{
			DestroyTestGrid(/*bWorldTearingDown*/true);
		}
	});

	// Engine exit with an active grid must not leave the static strong pointers to be released after UObject teardown.
	static FDelegateHandle EnginePreExitHandle = FCoreDelegates::OnEnginePreExit.AddLambda([]()
	{
		DestroyTestGrid();
	});

	// The Mass impl delivers custom primitive data through the per-entity-proxy path only (per-instance ISM delivery is UE-392781),
	// so bUseISMPath demonstrates the hybrid: batched far-row writes stage but do not render, while the mimic entity opts out and renders.
	AutoISM->Set(bUseISMPath);

	GTestGrid.DebugMaterial = TStrongObjectPtr<UMaterialInterface>(GridMaterial);
	verse::material* MaterialWrapper = NewObject<verse::material>(GetTransientPackage(), NAME_None, RF_Transient);
	MaterialWrapper->SetAssetPath(GTestGrid.DebugMaterial->GetPathName());
	GTestGrid.DebugMaterialWrapper = TStrongObjectPtr<verse::material>(MaterialWrapper);

	FVector GridOrigin = FVector::ZeroVector;
	FRotator ViewRotation = FRotator::ZeroRotator;
	if (APlayerController* PlayerController = World->GetFirstPlayerController())
	{
		FVector ViewLocation;
		PlayerController->GetPlayerViewPoint(ViewLocation, ViewRotation);
		GridOrigin = ViewLocation + ViewRotation.Vector() * GridDistanceFromViewer;
	}

	const double Spacing = 150.0;

	// Near row: legacy render impl. Far row: Mass impl. The impl factory re-registers on every CVar flip, and selection happens at component initialization.
	int32 SpawnedCount = 0;
	for (int32 RowIndex = 0; RowIndex < 2; ++RowIndex)
	{
		const bool bMassRow = RowIndex == 1;
		MassRendering->Set(bMassRow);

		for (int32 EntityIndex = 0; EntityIndex < CountPerRow; ++EntityIndex)
		{
			// In ISM mode the first Mass-row entity mimics a per-player-data user: it must opt out of batching and keep rendering colors while its siblings stay batched.
			const bool bMimicCustomPrimitiveDataUser = bMassRow && bUseISMPath && EntityIndex == 0;
			const FVector Location = GridOrigin + FVector((CountPerRow - 1) * Spacing * -0.5 + EntityIndex * Spacing, bMassRow ? Spacing * 2.0 : 0.0, 0.0);
			if (verse::entity* Entity = SpawnGridEntity(RootEntity, FTransform(FRotator::ZeroRotator, Location), MaterialWrapper, bMimicCustomPrimitiveDataUser))
			{
				GTestGrid.Entities.Add(Entity);
				++SpawnedCount;
			}
		}
	}
	MassRendering->Set(GTestGrid.bSavedMassRenderingEnabled);

	if (SpawnedCount == 0)
	{
		// This invocation latched the CVar overrides and cleanup delegate above; release them rather than leaving the session overridden with no grid.
		// Failures before the latch return directly instead, so a still-running previous grid survives a failed re-invocation untouched.
		DestroyTestGrid();
		OutputDevice.Log(TEXT("No entities could be spawned; the grid state was released."));
		return 0;
	}

	OutputDevice.Logf(TEXT("Spawned %d entities (near row legacy impl, far row Mass impl on the %s path)."),
		SpawnedCount,
		bUseISMPath ? TEXT("ISM") : TEXT("per-entity-proxy"));
	if (bUseISMPath)
	{
		OutputDevice.Log(TEXT("The first far-row entity carries a player_primitive_data_component:")
			TEXT(" it opts out of ISM batching and must cycle colors while its siblings stay gray."));
	}
	return SpawnedCount;
}

// Writes the color into every grid entity through the mesh_component seam; reports write/no-store counts to the output device.
static void WriteTestGridColor(const FLinearColor& Color, FOutputDevice& OutputDevice)
{
	int32 WrittenCount = 0;
	int32 NoStoreCount = 0;
	for (const TWeakObjectPtr<verse::entity>& Entity : GTestGrid.Entities)
	{
		verse::entity* Live = Entity.Get();
		verse::mesh_component* MeshComponent = Live ? Live->GetComponentByType<verse::mesh_component>() : nullptr;
		FCustomPrimitiveData* Data = MeshComponent ? MeshComponent->GetCustomPrimitiveDataForWrite() : nullptr;
		if (!Data)
		{
			++NoStoreCount;
			continue;
		}
		Data->Data = {Color.R, Color.G, Color.B, Color.A};
		MeshComponent->FlushCustomPrimitiveDataToScene();
		++WrittenCount;
	}

	OutputDevice.Logf(TEXT("Wrote %.2f %.2f %.2f to %d entities (%d without a custom primitive data store)."), Color.R, Color.G, Color.B, WrittenCount, NoStoreCount);
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdRunCustomPrimitiveDataTestSequence(
	TEXT("SceneGraph.Mass.Test.CustomPrimitiveData.RunSequence"),
	TEXT("One-shot visual comparison of the custom primitive data bridge: spawns the legacy-vs-Mass test grid")
	TEXT(" and cycles its color on a timer until SceneGraph.Mass.Test.CustomPrimitiveData.StopSequence is called. ")
	TEXT("Both rows must always show the same color. ")
	TEXT("Args: entities per row (default 8), seconds per color step (default 1.5), use ISM path 0/1 (default 0), material asset path ")
	TEXT("(default: the project-configured SceneGraph.Mass.Test.CustomPrimitiveData.GridMaterialPath cvar, else a transient CPD debug material in editor builds; ")
	TEXT("colors only show if the material reads custom primitive data slots 0-3)."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& OutputDevice)
	{
		// Resolve once so the spawned grid, the sequence timer, and the step clock all bind to the same world.
		World = ResolveTestGridWorld(World);
		const int32 CountPerRow = Args.Num() > 0 ? FMath::Clamp(FCString::Atoi(*Args[0]), MinEntitiesPerRow, MaxEntitiesPerRow) : 8;
		const float StepSeconds = Args.Num() > 1 ? FMath::Clamp(FCString::Atof(*Args[1]), MinStepSeconds, MaxStepSeconds) : 1.5f;
		const bool bUseISMPath = Args.Num() > 2 && FCString::Atoi(*Args[2]) != 0;
		const FString MaterialPath = Args.Num() > 3 ? Args[3] : FString();

		if (SpawnTestGrid(World, CountPerRow, bUseISMPath, MaterialPath, OutputDevice) == 0)
		{
			return;
		}

		GTestGrid.SequenceWorld = World;
		GTestGrid.SequenceStep = 0;
		GTestGrid.SequenceStartSeconds = World->GetTimeSeconds();

		World->GetTimerManager().SetTimer(GTestGrid.SequenceTimerHandle, FTimerDelegate::CreateLambda([]()
		{
			static const FLinearColor SequenceColors[] =
			{
				FLinearColor::Red,
				FLinearColor::Green,
				FLinearColor::Blue,
				FLinearColor::Yellow,
				FLinearColor(1.0f, 0.0f, 1.0f),
				FLinearColor::White,
			};

			UWorld* SequenceWorld = GTestGrid.SequenceWorld.Get();
			if (!SequenceWorld || GTestGrid.Entities.IsEmpty())
			{
				return;
			}

			const FLinearColor& Color = SequenceColors[GTestGrid.SequenceStep % UE_ARRAY_COUNT(SequenceColors)];
			++GTestGrid.SequenceStep;

			FStringOutputDevice StepOutput;
			WriteTestGridColor(Color, StepOutput);
			UE_LOGF(LogSceneGraphCpdTest, Display, "Sequence step %d (t=%.2fs): %ls",
				GTestGrid.SequenceStep,
				SequenceWorld->GetTimeSeconds() - GTestGrid.SequenceStartSeconds,
				*StepOutput);
		}), StepSeconds, /*bLoop*/true, /*FirstDelay*/0.0f);

		OutputDevice.Logf(TEXT("Sequence running: %d entities per row, one color every %.1fs.")
			TEXT(" Both rows must change together; stop with SceneGraph.Mass.Test.CustomPrimitiveData.StopSequence."),
			CountPerRow,
			StepSeconds);
	}));

static FAutoConsoleCommand CmdStopCustomPrimitiveDataTestSequence(
	TEXT("SceneGraph.Mass.Test.CustomPrimitiveData.StopSequence"),
	TEXT("Stops the custom primitive data test sequence: despawns the grid entities and restores the SceneGraph rendering console variables."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		DestroyTestGrid();
	}));

} // namespace UE::SceneGraphDebug

#endif // !UE_BUILD_SHIPPING
