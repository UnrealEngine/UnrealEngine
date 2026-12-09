// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreGlobals.h"

#if !UE_BUILD_SHIPPING

#include "Assets/AssetTypes.h"
#include "Camera/CameraActor.h"
#include "CapsuleLightEntityComponent.h"
#include "Colors/VerseColor.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "Light/MassEngineLightFragments.h"
#include "LightEntityComponent.h"
#include "Mass/EntityView.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "MeshEntityComponent.h"
#include "Misc/NotNull.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RectLightEntityComponent.h"
#include "SceneGraphMassCVarNames.h"
#include "SimulationEntity.h"
#include "SimulationEntitySubsystem.h"
#include "SphereLightEntityComponent.h"
#include "SpotLightEntityComponent.h"
#include "Templates/UniquePtr.h"
#include "TransformEntityComponent.h"
#include "UnrealClient.h"
#include "UObject/WeakObjectPtrTemplates.h"

/**
 * Debug harness for the two SceneGraph light presentation paths: proxy actor and Mass light fragments.
 *
 * SceneGraph.Mass.Test.LightStress.Start [Count=16] [RadiusCm=3000] [RadPerSec=0] [FlickerHz=0] [Types=SCPR]
 *   spawns a lit floor with pillars and Count light entities under the world's root simulation entity, cycling through
 *   the requested light types (S sphere, C capsule, P spot, R rect), each type in its own color so it is readable on screen.
 *   In a game world the player's view moves to a fixed camera above the ring, so screenshots of the two paths line up.
 *   The default count and intensity keep the light pools apart and the exposure readable; a perf run wants far more lights.
 *   Only the first 32 lights cast shadows, so a perf run does not exhaust the RHI's command lists on shadow passes.
 *   RadPerSec orbits the lights every frame: transform publication through the SceneGraph transform flush on the Mass path,
 *   through the proxy actor's SetActorTransform on the actor path.
 *   FlickerHz drives every light's intensity every frame: a setter republish plus LightDynamicPropertyChanged on the Mass path,
 *   a ULightComponent setter on the actor path.
 *   With both at 0 the scene is static, which is the setup for a visual A/B of the two paths.
 * SceneGraph.Mass.Test.LightStress.Stop
 *   despawns the entities and stops the animation.
 * SceneGraph.Mass.Test.LightStress.Capture <ScreenshotPath> [ScreenshotAfterSeconds=3] [QuitAfterSeconds=0]
 *   after a running Start, saves a screenshot of the fixed camera view to the absolute path once the exposure has settled,
 *   and with QuitAfterSeconds requests a clean engine exit at that time, so an unattended -game run with -tracefile
 *   leaves both a picture and a flushed trace behind.
 *   Both timers count from the Capture command, in world seconds.
 *
 * A light picks its path when it initializes, so set SceneGraph.Mass.Rendering.Lights.Enabled BEFORE Start.
 * Run in PIE or -game: an editor world always keeps the proxy actor.
 * Start reports how many lights present through Mass and how many through a proxy actor.
 */
namespace UE::SceneGraph::LightStress
{
static constexpr int32 DefaultLightCount = 16;
static constexpr int32 MaxLightCount = 4096;
static constexpr double DefaultRingRadiusCm = 3000.0;
static constexpr double MaxRingRadiusCm = 100000.0;
static constexpr double MaxAngularSpeedRadPerSec = 100.0;
static constexpr double MaxFlickerHz = 60.0;

/** Fraction of the ring radius used by the innermost ring; lights spread evenly from there to the full radius. */
static constexpr double InnerRingRadiusFraction = 0.25;

/** Height of the lights above the floor; the attenuation radius is sized to reach it with margin without merging neighbouring pools. */
static constexpr double LightHeightCm = 300.0;
static constexpr double AttenuationRadiusCm = 700.0;
static constexpr double BaseIntensityCandelas = 800.0;

/** The screenshot camera sits outside the ring, above it, looking at its center; both as fractions of the ring radius. */
static constexpr double CameraDistanceFraction = 1.6;
static constexpr double CameraHeightFraction = 0.9;

/** A flickering light swings between this fraction of the base intensity and the base intensity. */
static constexpr double FlickerFloorFraction = 0.1;

/**
 * Only the first lights cast shadows.
 * Every shadowed local light adds parallel shadow depth passes, and a few hundred of them exhaust the D3D12 command list slots
 * (a fatal "Too many residency sets are open concurrently"), so a large count stays a CPU-side test of the presentation paths.
 */
static constexpr int32 MaxShadowCastingLights = 32;

/** One pillar per this many lights, on the inner ring, so shadows and occlusion have something to land on. */
static constexpr int32 LightsPerPillar = 4;
static constexpr double PillarHeightCm = 300.0;
static constexpr double FloorThicknessCm = 20.0;
/** The floor extends this far past the outer ring. */
static constexpr double FloorMarginFraction = 1.3;

/** Prebuilt engine asset used for the floor and the pillars; its edge length is the unit the scales are expressed in. */
static const TCHAR* CubeMeshAssetPath = TEXT("/Engine/BasicShapes/Cube.Cube");
static constexpr double CubeEdgeCm = 100.0;

static constexpr TCHAR DefaultLightTypes[] = TEXT("SCPR");

struct FDrivenLight
{
	TWeakObjectPtr<verse::light_component> Light;
	TWeakObjectPtr<verse::transform_component> Transform;
	ESceneGraphLightType Type = ESceneGraphLightType::Sphere;
	/** Ring placement, fixed at spawn; the orbit adds the running angle. */
	double RingRadiusCm = 0.0;
	double PhaseRad = 0.0;
	FQuat Rotation = FQuat::Identity;
};

struct FState
{
	TWeakObjectPtr<UWorld> World;
	/** Every spawned entity, lights and scenery alike, removed by Stop. */
	TArray<TWeakObjectPtr<verse::entity>> Entities;
	TArray<FDrivenLight> Lights;
	/** Fixed viewpoint the player is switched to in game worlds, so both paths are captured from the same place. */
	TWeakObjectPtr<ACameraActor> Camera;
	double AngularSpeedRadPerSec = 0.0;
	double FlickerHz = 0.0;
	double AngleRad = 0.0;
	double TimeSeconds = 0.0;
	/**
	 * Unattended capture, armed by the Capture command.
	 * Negative times mean not requested.
	 */
	FString ScreenshotPath;
	double ScreenshotAtSeconds = -1.0;
	double QuitAtSeconds = -1.0;
	/**
	 * Set by Start when it flipped SceneGraph.CreateMassEntityOverride on.
	 * The release writes it back.
	 */
	bool bEnabledCreateMassEntityOverride = false;
	FDelegateHandle TickHandle;
	FDelegateHandle WorldCleanupHandle;

	// Unbinding in the destructor also covers module unload, where a still-bound delegate would call into the unloaded DLL.
	~FState()
	{
		FWorldDelegates::OnWorldTickStart.Remove(TickHandle);
		FWorldDelegates::OnPostWorldCleanup.Remove(WorldCleanupHandle);
	}
};

static TUniquePtr<FState> GState;

/** One saturated color per type, so a screenshot tells the types apart and exercises the color filter mapping. */
static FColor GetLightTypeColor(const ESceneGraphLightType Type)
{
	switch (Type)
	{
	case ESceneGraphLightType::Sphere:
		return FColor(255, 220, 160);
	case ESceneGraphLightType::Capsule:
		return FColor(80, 220, 255);
	case ESceneGraphLightType::Spot:
		return FColor(255, 90, 220);
	case ESceneGraphLightType::Rect:
		return FColor(120, 255, 120);
	default:
		return FColor::White;
	}
}

/** Parses the Types argument; letters that name no local light type are ignored, an empty result falls back to every type. */
static TArray<ESceneGraphLightType> ParseLightTypes(const FString& Argument)
{
	TArray<ESceneGraphLightType> Types;
	for (const TCHAR Letter : Argument)
	{
		switch (FChar::ToUpper(Letter))
		{
		case TEXT('S'):
			Types.Add(ESceneGraphLightType::Sphere);
			break;
		case TEXT('C'):
			Types.Add(ESceneGraphLightType::Capsule);
			break;
		case TEXT('P'):
			Types.Add(ESceneGraphLightType::Spot);
			break;
		case TEXT('R'):
			Types.Add(ESceneGraphLightType::Rect);
			break;
		default:
			break;
		}
	}
	if (Types.IsEmpty())
	{
		// Terminates: the default string is non-empty and every letter in it is handled above.
		return ParseLightTypes(DefaultLightTypes);
	}
	return Types;
}

/**
 * A clamped double argument, or Default when the argument is missing or not finite.
 * "nan" and "inf" parse cleanly and would otherwise end up in entity transforms.
 */
static double ParseClampedDouble(const TArray<FString>& Args, const int32 Index, const double Default, const double Min, const double Max)
{
	if (Args.Num() <= Index)
	{
		return Default;
	}
	const double Parsed = FCString::Atod(*Args[Index]);
	return FMath::IsFinite(Parsed) ? FMath::Clamp(Parsed, Min, Max) : Default;
}

/** The intensity setter is declared per light class, so the type dispatch happens here. */
static void SetLightIntensity(TNotNull<verse::light_component*> Light, const ESceneGraphLightType Type, const double Intensity)
{
	verse::light_component* LightPtr = Light;
	switch (Type)
	{
	case ESceneGraphLightType::Sphere:
		CastChecked<verse::sphere_light_component>(LightPtr)->SetIntensity(Eaccessor{}, Intensity);
		break;
	case ESceneGraphLightType::Capsule:
		CastChecked<verse::capsule_light_component>(LightPtr)->SetIntensity(Eaccessor{}, Intensity);
		break;
	case ESceneGraphLightType::Spot:
		CastChecked<verse::spot_light_component>(LightPtr)->SetIntensity(Eaccessor{}, Intensity);
		break;
	case ESceneGraphLightType::Rect:
		CastChecked<verse::rect_light_component>(LightPtr)->SetIntensity(Eaccessor{}, Intensity);
		break;
	default:
		checkNoEntry();
		break;
	}
}

/** Adds and configures the light component of the requested type on a detached entity. */
static verse::light_component* CreateLightComponent(TNotNull<verse::entity*> Entity, const ESceneGraphLightType Type, const bool bCastShadows)
{
	verse::light_component* Light = nullptr;
	switch (Type)
	{
	case ESceneGraphLightType::Sphere:
	{
		verse::sphere_light_component* Sphere = Entity->GetOrCreateComponentByType<verse::sphere_light_component>();
		Sphere->SetIntensity(Eaccessor{}, BaseIntensityCandelas);
		Sphere->SetAttenuationRadius(Eaccessor{}, TOptional<double>(AttenuationRadiusCm));
		Sphere->SetSourceRadius(Eaccessor{}, 10.0);
		Light = Sphere;
		break;
	}
	case ESceneGraphLightType::Capsule:
	{
		verse::capsule_light_component* Capsule = Entity->GetOrCreateComponentByType<verse::capsule_light_component>();
		Capsule->SetIntensity(Eaccessor{}, BaseIntensityCandelas);
		Capsule->SetAttenuationRadius(Eaccessor{}, TOptional<double>(AttenuationRadiusCm));
		Capsule->SetSourceRadius(Eaccessor{}, 10.0);
		Capsule->SetSourceLength(Eaccessor{}, 120.0);
		Light = Capsule;
		break;
	}
	case ESceneGraphLightType::Spot:
	{
		verse::spot_light_component* Spot = Entity->GetOrCreateComponentByType<verse::spot_light_component>();
		Spot->SetIntensity(Eaccessor{}, BaseIntensityCandelas);
		Spot->SetAttenuationRadius(Eaccessor{}, TOptional<double>(AttenuationRadiusCm));
		Spot->SetSourceRadius(Eaccessor{}, 10.0);
		Spot->SetInnerConeAngleDegrees(Eaccessor{}, 20.0);
		Spot->SetOuterConeAngleDegrees(Eaccessor{}, 40.0);
		Light = Spot;
		break;
	}
	case ESceneGraphLightType::Rect:
	{
		verse::rect_light_component* Rect = Entity->GetOrCreateComponentByType<verse::rect_light_component>();
		Rect->SetIntensity(Eaccessor{}, BaseIntensityCandelas);
		Rect->SetAttenuationRadius(Eaccessor{}, TOptional<double>(AttenuationRadiusCm));
		Rect->SetSourceWidth(Eaccessor{}, 64.0);
		Rect->SetSourceHeight(Eaccessor{}, 64.0);
		Rect->SetBarnDoorAngleDegrees(Eaccessor{}, 88.0);
		Rect->SetBarnDoorLength(Eaccessor{}, 20.0);
		Light = Rect;
		break;
	}
	default:
		checkNoEntry();
		return nullptr;
	}

	Light->SetColorFilter(Eaccessor{}, verse::Colors::ToColor(GetLightTypeColor(Type)));
	Light->SetCastShadows(Eaccessor{}, bCastShadows);
	return Light;
}

/**
 * Creates a detached entity carrying a transform at the given global transform.
 * Detached, so the components are configured before the batched add initializes them and they pick their path on the final setup.
 */
static verse::entity* CreateDetachedEntity(TNotNull<verse::simulation_entity*> RootEntity, const FTransform& GlobalTransform, verse::transform_component*& OutTransform)
{
	// Constructed directly: CreateEntityNative adds the entity to its parent on the spot, which would run the whole lifecycle once with no components.
	verse::entity* Entity = NewObject<verse::entity>(RootEntity, NAME_None, RF_Transient);
	OutTransform = Entity->GetOrCreateComponentByType<verse::transform_component>();
	OutTransform->SetGlobalFTransform(GlobalTransform);
	return Entity;
}

/** A cube mesh entity, scaled in cube edges; the scenery the lights fall on. */
static verse::entity* CreateSceneryEntity(TNotNull<verse::simulation_entity*> RootEntity, const FVector& Location, const FVector& ScaleInCubeEdges)
{
	verse::transform_component* Transform = nullptr;
	verse::entity* Entity = CreateDetachedEntity(RootEntity, FTransform(FQuat::Identity, Location, ScaleInCubeEdges), Transform);
	if (Entity == nullptr)
	{
		return nullptr;
	}

	verse::mesh_component* MeshComponent = Entity->GetOrCreateComponentByType<verse::mesh_component>();
	verse::mesh* MeshAsset = NewObject<verse::mesh>(MeshComponent, NAME_None, RF_Transient);
	MeshAsset->SetAssetPath(CubeMeshAssetPath);
	MeshComponent->Mesh.Init(MeshAsset, MeshComponent);
	return Entity;
}

static void TickLights(UWorld* World, ELevelTick /*TickType*/, float DeltaSeconds)
{
	if (!GState.IsValid() || World != GState->World.Get())
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphLightStress::Tick);

	GState->TimeSeconds += DeltaSeconds;
	GState->AngleRad += GState->AngularSpeedRadPerSec * DeltaSeconds;

	if (GState->ScreenshotAtSeconds >= 0.0 && GState->TimeSeconds >= GState->ScreenshotAtSeconds)
	{
		// The request is consumed by the next frame's viewport present; a HighResShot console command would not fire from here.
		FScreenshotRequest::RequestScreenshot(GState->ScreenshotPath, /*bInShowUI*/ false, /*bAddFilenameSuffix*/ false);
		GState->ScreenshotAtSeconds = -1.0;
	}
	if (GState->QuitAtSeconds >= 0.0 && GState->TimeSeconds >= GState->QuitAtSeconds)
	{
		// A clean exit, so a -tracefile trace is flushed and the world cleanup releases the harness.
		GState->QuitAtSeconds = -1.0;
		FPlatformMisc::RequestExit(/*Force*/ false);
	}

	const bool bOrbits = GState->AngularSpeedRadPerSec != 0.0;
	const bool bFlickers = GState->FlickerHz > 0.0;
	if (!bOrbits && !bFlickers)
	{
		return;
	}

	for (const FDrivenLight& Driven : GState->Lights)
	{
		verse::light_component* Light = Driven.Light.Get();
		verse::transform_component* Transform = Driven.Transform.Get();
		if (Light == nullptr || Transform == nullptr)
		{
			continue;
		}

		if (bOrbits)
		{
			const double AngleRad = Driven.PhaseRad + GState->AngleRad;
			const FVector Location(Driven.RingRadiusCm * FMath::Cos(AngleRad), Driven.RingRadiusCm * FMath::Sin(AngleRad), LightHeightCm);
			Transform->SetGlobalFTransform(FTransform(Driven.Rotation, Location));
		}

		if (bFlickers)
		{
			// Each light flickers at its own phase so the ring never changes in lockstep.
			const double Wave = 0.5 + 0.5 * FMath::Sin(UE_DOUBLE_TWO_PI * GState->FlickerHz * GState->TimeSeconds + Driven.PhaseRad);
			SetLightIntensity(Light, Driven.Type, BaseIntensityCandelas * (FlickerFloorFraction + (1.0 - FlickerFloorFraction) * Wave));
		}
	}
}

/** Unbinds every delegate the harness owns and drops its state. Safe to call with no harness running. */
static void ReleaseStressState()
{
	if (!GState.IsValid())
	{
		return;
	}

	if (GState->bEnabledCreateMassEntityOverride)
	{
		if (IConsoleVariable* CreateMassEntityOverrideCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SceneGraph.CreateMassEntityOverride")))
		{
			CreateMassEntityOverrideCVar->Set(false);
		}
	}

	// ~FState unbinds the delegates.
	GState.Reset();
}

static void StopStress(FOutputDevice& OutputDevice)
{
	if (!GState.IsValid())
	{
		OutputDevice.Log(TEXT("SceneGraph light stress is not running."));
		return;
	}

	// Hand the view back to the pawn before the camera goes away.
	if (ACameraActor* Camera = GState->Camera.Get())
	{
		UWorld* CameraWorld = GState->World.Get();
		if (APlayerController* PlayerController = CameraWorld ? CameraWorld->GetFirstPlayerController() : nullptr)
		{
			if (PlayerController->GetViewTarget() == Camera && PlayerController->GetPawn() != nullptr)
			{
				PlayerController->SetViewTarget(PlayerController->GetPawn());
			}
		}
		Camera->Destroy();
		GState->Camera.Reset();
	}

	int32 RemovedCount = 0;
	TArray<TWeakObjectPtr<verse::entity>> FailedEntities;
	for (const TWeakObjectPtr<verse::entity>& WeakEntity : GState->Entities)
	{
		if (verse::entity* Entity = WeakEntity.Get())
		{
			if (Entity->RemoveFromParentNative())
			{
				++RemovedCount;
			}
			else
			{
				FailedEntities.Add(Entity);
			}
		}
	}

	if (FailedEntities.IsEmpty())
	{
		OutputDevice.Logf(TEXT("SceneGraph light stress stopped, removed %d entities."), RemovedCount);
		ReleaseStressState();
	}
	else
	{
		// Keep only the failures so another Stop can retry them; the animation stops either way.
		GState->Entities = MoveTemp(FailedEntities);
		GState->Lights.Reset();
		OutputDevice.Logf(TEXT("SceneGraph light stress stopped, removed %d entities but %d failed to detach - run Stop again to retry those.")
			, RemovedCount, GState->Entities.Num());
	}
}

static void StartStress(const TArray<FString>& Args, UWorld* World, FOutputDevice& OutputDevice)
{
	if (World == nullptr)
	{
		OutputDevice.Log(ELogVerbosity::Error, TEXT("SceneGraph light stress requires a world."));
		return;
	}

	// Validate before tearing anything down: a Start that cannot succeed must not kill a run already in progress.
	// An empty world has no simulation entity yet, so create it on demand: the harness is meant to run in one.
	if (USimulationEntitySubsystem* SimulationSubsystem = World->GetSubsystem<USimulationEntitySubsystem>())
	{
		SimulationSubsystem->GetOrCreateSimulationEntityActor();
	}
	verse::simulation_entity* RootEntity = ASimulationEntity::GetRootSimulationEntity(World);
	if (RootEntity == nullptr)
	{
		OutputDevice.Log(ELogVerbosity::Error, TEXT("SceneGraph light stress: no root simulation entity in this world."));
		return;
	}

	if (GState.IsValid())
	{
		StopStress(OutputDevice);
		if (GState.IsValid())
		{
			// A partially-failed Stop kept its state for retries; this Start supersedes it, so release anyway
			// (delegates unbound, CVar ownership restored) - but say what gets abandoned.
			OutputDevice.Logf(ELogVerbosity::Warning,
				TEXT("SceneGraph light stress: abandoning %d entities that failed to detach; they stay in the scene untracked."), GState->Entities.Num());
			ReleaseStressState();
		}
	}

	// The Mass light path needs a Mass entity, so force Mass entity creation on when the project runs with it disabled.
	// Reset by ReleaseStressState.
	bool bEnabledCreateMassEntityOverride = false;
	if (!UE::SceneGraphAPI::Mass::IsMassEnabled())
	{
		if (IConsoleVariable* CreateMassEntityOverrideCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SceneGraph.CreateMassEntityOverride")))
		{
			// Only a verified false -> true flip is owned (and later reset): a higher-priority setter silently rejects the write.
			const bool bPreviousValue = CreateMassEntityOverrideCVar->GetBool();
			CreateMassEntityOverrideCVar->Set(true);
			bEnabledCreateMassEntityOverride = !bPreviousValue && CreateMassEntityOverrideCVar->GetBool();
			OutputDevice.Log(bEnabledCreateMassEntityOverride
				? TEXT("SceneGraph light stress: Mass entity creation was disabled; enabling SceneGraph.CreateMassEntityOverride while the stress runs.")
				: TEXT("SceneGraph light stress: could not enable SceneGraph.CreateMassEntityOverride - it is set at a higher priority."));
		}
	}

	const IConsoleVariable* MassLightsCVar = IConsoleManager::Get().FindConsoleVariable(UE::SceneGraphConfig::MassLightsRenderingEnabledCVarName);
	const bool bMassLightsRequested = MassLightsCVar != nullptr && MassLightsCVar->GetBool();
	if (bMassLightsRequested && !World->IsGameWorld())
	{
		OutputDevice.Logf(ELogVerbosity::Warning,
			TEXT("SceneGraph light stress: %s is true but this is not a game world, so every light keeps its proxy actor. Run in PIE or -game."),
			UE::SceneGraphConfig::MassLightsRenderingEnabledCVarName);
	}

	// Preload once so per-entity component initialization does not pay a synchronous asset load.
	UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, CubeMeshAssetPath);
	if (CubeMesh == nullptr)
	{
		OutputDevice.Logf(ELogVerbosity::Warning, TEXT("SceneGraph light stress: failed to load '%s'; continuing without floor and pillars."), CubeMeshAssetPath);
	}

	const int32 LightCount = FMath::Clamp((Args.Num() > 0) ? FCString::Atoi(*Args[0]) : DefaultLightCount, 1, MaxLightCount);
	const double RingRadiusCm = ParseClampedDouble(Args, 1, DefaultRingRadiusCm, 0.0, MaxRingRadiusCm);
	const TArray<ESceneGraphLightType> Types = ParseLightTypes((Args.Num() > 4) ? Args[4] : FString(DefaultLightTypes));

	GState = MakeUnique<FState>();
	GState->World = World;
	GState->bEnabledCreateMassEntityOverride = bEnabledCreateMassEntityOverride;
	GState->AngularSpeedRadPerSec = ParseClampedDouble(Args, 2, 0.0, -MaxAngularSpeedRadPerSec, MaxAngularSpeedRadPerSec);
	GState->FlickerHz = ParseClampedDouble(Args, 3, 0.0, 0.0, MaxFlickerHz);
	GState->Lights.Reserve(LightCount);

	TArray<TNotNull<verse::entity*>> EntitiesToAdd;
	EntitiesToAdd.Reserve(LightCount + 1 + LightCount / LightsPerPillar);

	if (CubeMesh != nullptr)
	{
		const double FloorHalfExtentCm = RingRadiusCm * FloorMarginFraction;
		const FVector FloorScale(2.0 * FloorHalfExtentCm / CubeEdgeCm, 2.0 * FloorHalfExtentCm / CubeEdgeCm, FloorThicknessCm / CubeEdgeCm);
		if (verse::entity* Floor = CreateSceneryEntity(RootEntity, FVector(0.0, 0.0, -0.5 * FloorThicknessCm), FloorScale))
		{
			EntitiesToAdd.Add(Floor);
		}

		const int32 PillarCount = LightCount / LightsPerPillar;
		for (int32 PillarIndex = 0; PillarIndex < PillarCount; ++PillarIndex)
		{
			const double AngleRad = (UE_DOUBLE_TWO_PI * PillarIndex) / PillarCount;
			const double PillarRingRadiusCm = RingRadiusCm * 0.5 * (InnerRingRadiusFraction + 1.0);
			const FVector Location(PillarRingRadiusCm * FMath::Cos(AngleRad), PillarRingRadiusCm * FMath::Sin(AngleRad), 0.5 * PillarHeightCm);
			if (verse::entity* Pillar = CreateSceneryEntity(RootEntity, Location, FVector(1.0, 1.0, PillarHeightCm / CubeEdgeCm)))
			{
				EntitiesToAdd.Add(Pillar);
			}
		}
	}

	// Spots and rects point straight down at the floor; spheres and capsules are omnidirectional and keep the identity rotation.
	const FQuat DownwardRotation = FRotator(-90.0, 0.0, 0.0).Quaternion();

	for (int32 Index = 0; Index < LightCount; ++Index)
	{
		FDrivenLight Driven;
		Driven.Type = Types[Index % Types.Num()];
		// Every light gets a distinct phase and ring so the set stays spatially spread, static or orbiting.
		Driven.PhaseRad = (UE_DOUBLE_TWO_PI * Index) / LightCount;
		const double RingFraction = (LightCount > 1) ? (InnerRingRadiusFraction + (1.0 - InnerRingRadiusFraction) * Index / (LightCount - 1)) : 1.0;
		Driven.RingRadiusCm = RingRadiusCm * RingFraction;
		Driven.Rotation = (Driven.Type == ESceneGraphLightType::Spot || Driven.Type == ESceneGraphLightType::Rect) ? DownwardRotation : FQuat::Identity;

		const FVector Location(Driven.RingRadiusCm * FMath::Cos(Driven.PhaseRad), Driven.RingRadiusCm * FMath::Sin(Driven.PhaseRad), LightHeightCm);
		verse::transform_component* Transform = nullptr;
		verse::entity* Entity = CreateDetachedEntity(RootEntity, FTransform(Driven.Rotation, Location), Transform);
		if (Entity == nullptr)
		{
			break;
		}

		Driven.Light = CreateLightComponent(Entity, Driven.Type, /*bCastShadows*/ Index < MaxShadowCastingLights);
		Driven.Transform = Transform;
		GState->Lights.Add(Driven);
		EntitiesToAdd.Add(Entity);
	}

	// One batched add: every light initializes and enters the scene together, the way a level's entities do.
	if (!RootEntity->AddEntitiesNative(EntitiesToAdd))
	{
		OutputDevice.Log(ELogVerbosity::Error, TEXT("SceneGraph light stress: adding the entities to the scene failed."));
	}
	for (const TNotNull<verse::entity*>& Entity : EntitiesToAdd)
	{
		GState->Entities.Add(Entity);
	}

	// Always bound: a static scene still needs the tick for a later Capture, and the tick early-outs when there is nothing to do.
	GState->TickHandle = FWorldDelegates::OnWorldTickStart.AddStatic(&TickLights);

	// A fixed viewpoint, so the A/B screenshots of the two paths line up pixel for pixel.
	if (World->IsGameWorld())
	{
		const FVector CameraLocation(-RingRadiusCm * CameraDistanceFraction, 0.0, RingRadiusCm * CameraHeightFraction);
		const FRotator CameraRotation = FRotationMatrix::MakeFromX(FVector::ZeroVector - CameraLocation).Rotator();
		if (ACameraActor* Camera = World->SpawnActor<ACameraActor>(CameraLocation, CameraRotation))
		{
			GState->Camera = Camera;
			if (APlayerController* PlayerController = World->GetFirstPlayerController())
			{
				PlayerController->SetViewTarget(Camera);
			}
		}
	}

	// The harness keys off one world, so release it with that world instead of leaving the global tick binding
	// (and the entity list) alive for the rest of the process when nobody runs the Stop command.
	GState->WorldCleanupHandle = FWorldDelegates::OnPostWorldCleanup.AddLambda(
		[](UWorld* CleanedUpWorld, bool /*bSessionEnded*/, bool /*bCleanupResources*/)
		{
			if (GState.IsValid() && GState->World == CleanedUpWorld)
			{
				ReleaseStressState();
			}
		});

	int32 MassLightCount = 0;
	int32 ProxyLightCount = 0;
	int32 CountPerType[static_cast<uint8>(ESceneGraphLightType::Num)] = {};
	for (const FDrivenLight& Driven : GState->Lights)
	{
		const verse::light_component* Light = Driven.Light.Get();
		if (Light == nullptr)
		{
			continue;
		}
		++CountPerType[static_cast<uint8>(Driven.Type)];
		if (Light->GetProxyLightComponent() != nullptr)
		{
			++ProxyLightCount;
		}
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Light->GetEntityChecked());
		if (View.IsValid() && View.GetFragmentDataPtr<FMassLightFragment>() != nullptr)
		{
			++MassLightCount;
		}
	}

	OutputDevice.Logf(TEXT("SceneGraph light stress started: %d lights (%d sphere, %d capsule, %d spot, %d rect) on a %.0f cm ring, %.2f rad/s, flicker %.1f Hz;"
		" %d present through Mass light fragments, %d through a proxy actor."),
		GState->Lights.Num(),
		CountPerType[static_cast<uint8>(ESceneGraphLightType::Sphere)],
		CountPerType[static_cast<uint8>(ESceneGraphLightType::Capsule)],
		CountPerType[static_cast<uint8>(ESceneGraphLightType::Spot)],
		CountPerType[static_cast<uint8>(ESceneGraphLightType::Rect)],
		RingRadiusCm,
		GState->AngularSpeedRadPerSec,
		GState->FlickerHz,
		MassLightCount,
		ProxyLightCount);

	if (MassLightCount + ProxyLightCount < GState->Lights.Num())
	{
		OutputDevice.Logf(ELogVerbosity::Error,
			TEXT("SceneGraph light stress: %d lights present through neither path."), GState->Lights.Num() - MassLightCount - ProxyLightCount);
	}
	if (bMassLightsRequested && MassLightCount == 0 && World->IsGameWorld())
	{
		OutputDevice.Logf(ELogVerbosity::Error,
			TEXT("SceneGraph light stress: %s is true but no light took the Mass path; check SceneGraph.CreateMassEntity."),
			UE::SceneGraphConfig::MassLightsRenderingEnabledCVarName);
	}
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdLightStressStart(
	TEXT("SceneGraph.Mass.Test.LightStress.Start"),
	TEXT("Spawns a lit floor and a ring of SceneGraph light entities, cycling through the requested types, to compare the proxy actor and Mass light paths."
		"\nRadPerSec orbits the lights every frame, FlickerHz animates their intensity every frame; both 0 gives a static scene for a visual A/B."
		"\nSet SceneGraph.Mass.Rendering.Lights.Enabled before Start and run in PIE or -game."
		"\nIn a game world the view switches to a fixed camera above the ring; Stop hands it back to the pawn."
		"\nUsage: SceneGraph.Mass.Test.LightStress.Start [Count=16] [RadiusCm=3000] [RadPerSec=0] [FlickerHz=0] [Types=SCPR]"),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&StartStress));

static void CaptureStress(const TArray<FString>& Args, FOutputDevice& OutputDevice)
{
	if (!GState.IsValid())
	{
		OutputDevice.Log(ELogVerbosity::Error, TEXT("SceneGraph light stress: Capture needs a running Start."));
		return;
	}
	if (Args.IsEmpty() || Args[0].IsEmpty())
	{
		OutputDevice.Log(ELogVerbosity::Error, TEXT("SceneGraph light stress: Capture needs the screenshot path as its first argument."));
		return;
	}

	static constexpr double DefaultScreenshotAfterSeconds = 3.0;
	static constexpr double MaxDelaySeconds = 3600.0;
	const double ScreenshotAfterSeconds = ParseClampedDouble(Args, 1, DefaultScreenshotAfterSeconds, 0.0, MaxDelaySeconds);
	const double QuitAfterSeconds = ParseClampedDouble(Args, 2, 0.0, 0.0, MaxDelaySeconds);

	GState->ScreenshotPath = Args[0];
	GState->ScreenshotAtSeconds = GState->TimeSeconds + ScreenshotAfterSeconds;
	GState->QuitAtSeconds = (QuitAfterSeconds > 0.0) ? GState->TimeSeconds + QuitAfterSeconds : -1.0;

	OutputDevice.Logf(TEXT("SceneGraph light stress: screenshot to '%s' in %.1f s%s.")
		, *GState->ScreenshotPath
		, ScreenshotAfterSeconds
		, (QuitAfterSeconds > 0.0) ? *FString::Printf(TEXT(", engine exit in %.1f s"), QuitAfterSeconds) : TEXT(""));
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdLightStressCapture(
	TEXT("SceneGraph.Mass.Test.LightStress.Capture"),
	TEXT("After a running Start, saves a screenshot of the fixed camera view to the given absolute path once the exposure has settled,"
		" and optionally requests a clean engine exit, for unattended -game runs with -tracefile."
		"\nUsage: SceneGraph.Mass.Test.LightStress.Capture <ScreenshotPath> [ScreenshotAfterSeconds=3] [QuitAfterSeconds=0]"),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* /*World*/, FOutputDevice& OutputDevice)
		{
			CaptureStress(Args, OutputDevice);
		}));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdLightStressStop(
	TEXT("SceneGraph.Mass.Test.LightStress.Stop"),
	TEXT("Stops the SceneGraph light stress and despawns its entities."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& /*Args*/, UWorld* /*World*/, FOutputDevice& OutputDevice)
		{
			StopStress(OutputDevice);
		}));

} // namespace UE::SceneGraph::LightStress

#endif // !UE_BUILD_SHIPPING
