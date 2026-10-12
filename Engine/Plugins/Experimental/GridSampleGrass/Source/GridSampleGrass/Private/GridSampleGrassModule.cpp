// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "InstancedStaticMeshDelegates.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "LandscapeProxy.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "GridSampleGrassComponent.h"
#include "GridSampleGrassExclusionComponent.h"
#include "GridSampleGrassRenderer.h"
#include "GridSampleGrassSceneProxy.h"
#include "ShaderCore.h"

#if WITH_EDITOR
#include "Editor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "LandscapeSubsystem.h"
#include "Misc/TransactionObjectEvent.h"
#include "PhysicsEngine/BodySetup.h"
#include "UObject/UnrealType.h"
#endif

static TAutoConsoleVariable<int32> CVarGridSampleGrass(
	TEXT("r.GridSampleGrass"),
	0,
	TEXT("Enables the grid sample grass rendering technique.\n")
	TEXT(" 0: off (default)\n")
	TEXT(" 1: on"),
	ECVF_Scalability | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGridSampleGrassQuality(
	TEXT("r.GridSampleGrass.Quality"),
	3,
	TEXT("Quality level for grid sample grass (0=lowest .. 3=highest). Scales grid resolution, ring distances, bin capacities and impostor atlas resolution, and demotes every clump ring one blade-detail step on the lower tiers. Applied live: grass components re-register when it changes."),
	ECVF_Scalability | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarGridSampleGrassDensityScale(
	TEXT("r.GridSampleGrass.DensityScale"),
	1.0f,
	TEXT("Global density multiplier for grid sample grass instances, 0..1. Values above 1 are clamped: bin capacities are sized for full density, so the scale can only thin."),
	ECVF_Scalability | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGridSampleGrassDeformation(
	TEXT("r.GridSampleGrass.Deformation"),
	1,
	TEXT("Grass deformation from interactors."),
	ECVF_Scalability | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarGridSampleGrassDeformationScale(
	TEXT("r.GridSampleGrass.DeformationScale"),
	1.0f,
	TEXT("Multiplier on how far deformation bends the grass (bend reach and height loss). 0 keeps deformed grass upright, 1 = as authored."),
	ECVF_Scalability | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarGridSampleGrassDeformationRecoverySeconds(
	TEXT("r.GridSampleGrass.DeformationRecoverySeconds"),
	-1.0f,
	TEXT("Overrides how long deformed grass takes to stand back up, in seconds.\n")
	TEXT(" <= 0: use the component's authored RecoverySeconds (default)\n")
	TEXT(" > 0: global override, applied live"),
	ECVF_Scalability | ECVF_RenderThreadSafe);

#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<int32> CVarGridSampleGrassForceRing(
	TEXT("r.GridSampleGrass.ForceRing"),
	-1,
	TEXT("Debug: collapse every instance into ONE ring at all distances, instead of picking by distance.\n")
	TEXT(" -1: off, rings picked by distance (default)\n")
	TEXT("  0..3: the INDEX of the ring to use everywhere. What you get is whatever content you authored\n")
	TEXT("        there - Clump at its Clump Lod step, MergedClump or ImpostorCards - so to see merged\n")
	TEXT("        geometry at all distances, pass the index of your MergedClump ring. The ring layout,\n")
	TEXT("        with each ring's Clump Lod, blade count and triangle budget, is logged when a proxy is\n")
	TEXT("        created, at Verbose verbosity on LogGridSampleGrass.\n"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGridSampleGrassForceType(
	TEXT("r.GridSampleGrass.ForceType"),
	-1,
	TEXT("Debug: grow ONE grass type everywhere, instead of picking per cell by weight.\n")
	TEXT(" -1: off, types picked by the seed layer (default)\n")
	TEXT("  0..7: the INDEX into Grass Types to use everywhere, clamped to the last type. Placement,\n")
	TEXT("        density and rings are unchanged; only the type choice is overridden, so use it to\n")
	TEXT("        isolate one type while tuning its shape or color.\n"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGridSampleGrassDebug(
	TEXT("r.GridSampleGrass.Debug"),
	0,
	TEXT("Debug visualization for grid sample grass.\n")
	TEXT(" 0: off\n")
	TEXT(" 1: tint by ring content (red clump, yellow merged, blue cards), dimmed with ring index\n")
	TEXT(" 2: disable the compute frustum cull - is a disappearance culling or emission?\n")
	TEXT(" 3: seed gridmap + deformation gridmap + impostor atlas + exclusion coverage + height (grey, magenta invalid) overlays at once"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGridSampleGrassForceGridmapUpdate(
	TEXT("r.GridSampleGrass.ForceGridmapUpdate"),
	0,
	TEXT("Regenerates the gridmaps and instance buffers every frame, instead of only when the clipmap window moves.\n")
	TEXT(" 0: off, buffers are reused while the camera and deformation are quiet (default)\n")
	TEXT(" 1: seed, deformation and expansion run every frame"),
	ECVF_RenderThreadSafe);
#endif

namespace GridSampleGrassCVars
{
	// The height feed reads this from its game-thread tick, the renderer from the render thread.
	bool IsEnabled()
	{
		return CVarGridSampleGrass.GetValueOnAnyThread() != 0;
	}

	int32 GetQualityAnyThread()
	{
		return CVarGridSampleGrassQuality.GetValueOnAnyThread();
	}

	float GetDensityScale()
	{
		return FMath::Min(CVarGridSampleGrassDensityScale.GetValueOnRenderThread(), 1.0f);
	}

	bool IsDeformationEnabled()
	{
		return CVarGridSampleGrassDeformation.GetValueOnRenderThread() != 0;
	}

	float GetDeformationScale()
	{
		return CVarGridSampleGrassDeformationScale.GetValueOnRenderThread();
	}

	float GetDeformationRecoverySecondsOverride()
	{
		return CVarGridSampleGrassDeformationRecoverySeconds.GetValueOnRenderThread();
	}

	int32 GetForceRing()
	{
#if !UE_BUILD_SHIPPING
		// AnyThread: the proxy constructor also sizes bins from this on the game thread.
		return CVarGridSampleGrassForceRing.GetValueOnAnyThread();
#else
		return -1;
#endif
	}

	int32 GetForceType()
	{
#if !UE_BUILD_SHIPPING
		return CVarGridSampleGrassForceType.GetValueOnAnyThread();
#else
		return -1;
#endif
	}

	bool IsGridmapUpdateForced()
	{
#if !UE_BUILD_SHIPPING
		return CVarGridSampleGrassForceGridmapUpdate.GetValueOnRenderThread() != 0;
#else
		return false;
#endif
	}

	EGridSampleGrassDebugMode GetDebugMode()
	{
#if !UE_BUILD_SHIPPING
		switch (CVarGridSampleGrassDebug.GetValueOnRenderThread())
		{
		case (int32)EGridSampleGrassDebugMode::LodTint:
			return EGridSampleGrassDebugMode::LodTint;
		case (int32)EGridSampleGrassDebugMode::DisableCull:
			return EGridSampleGrassDebugMode::DisableCull;
		case (int32)EGridSampleGrassDebugMode::AllOverlays:
			return EGridSampleGrassDebugMode::AllOverlays;
		default:
			return EGridSampleGrassDebugMode::Off;
		}
#else
		return EGridSampleGrassDebugMode::Off;
#endif
	}
}

namespace GridSampleGrassExclusion
{
static TSet<TWeakObjectPtr<const UWorld>> PendingCoverageWorlds;
// Worlds whose footprints are all rebuilt, always also in PendingCoverageWorlds.
static TSet<TWeakObjectPtr<const UWorld>> FullRebuildWorlds;
// Actors whose footprints are rebuilt when their world next updates.
static TSet<TWeakObjectPtr<const AActor>> DirtyActors;
static TSet<TWeakObjectPtr<const UWorld>> PendingMovedWorlds;
static TMap<TWeakObjectPtr<const UWorld>, double> LastMovementRebuildSecondsByWorld;
// Limit moving props to a few updates per second because each update scans footprints and rebuilds coverage.
static constexpr double MovementRebuildIntervalSeconds = 0.25;
// Worker-thread movement requests wait here until the end-of-frame update moves them to PendingMovedWorlds.
static FCriticalSection WorkerMovedWorldsLock;
static TSet<TWeakObjectPtr<const UWorld>> WorkerMovedWorlds;
static TSet<TWeakObjectPtr<const AActor>> WorkerDirtyActors;

void RequestRebuild(const UWorld* World)
{
	check(IsInGameThread());
	if (World && FApp::CanEverRender())
	{
		FullRebuildWorlds.Add(World);
		PendingCoverageWorlds.Add(World);
	}
}

void RequestActorRebuild(const AActor* Actor)
{
	const UWorld* World = Actor ? Actor->GetWorld() : nullptr;
	if (!World || !FApp::CanEverRender())
	{
		return;
	}
	if (!IsInGameThread())
	{
		FScopeLock Lock(&WorkerMovedWorldsLock);
		WorkerDirtyActors.Add(Actor);
		WorkerMovedWorlds.Add(World);
		return;
	}
	DirtyActors.Add(Actor);
	PendingMovedWorlds.Add(World);
}

void RequestMovementRebuild(const UWorld* World)
{
	if (!World || !FApp::CanEverRender())
	{
		return;
	}
	if (!IsInGameThread())
	{
		// The callback can run on a worker thread, so leave the world for the end-of-frame update instead of queuing a task.
		FScopeLock Lock(&WorkerMovedWorldsLock);
		WorkerMovedWorlds.Add(World);
		return;
	}
	PendingMovedWorlds.Add(World);
}

// Actors with registered exclusion components, counted per component. The instance delegate is bound only while this is not empty.
static TMap<TWeakObjectPtr<const AActor>, int32> ExclusionOwners;
static FDelegateHandle InstancesChangedHandle;

/** Adding or removing instances moves no component, so watch the instanced meshes of exclusion actors here. */
static void OnInstancesChanged(UInstancedStaticMeshComponent* Component, TArrayView<const FInstancedStaticMeshDelegates::FInstanceIndexUpdateData> Updates)
{
	// Destroy broadcasts can come from garbage collection. The actor updates when its exclusion component unregisters.
	const bool bDestroyed = Updates.ContainsByPredicate([](const FInstancedStaticMeshDelegates::FInstanceIndexUpdateData& Update) { return Update.Type == FInstancedStaticMeshDelegates::EInstanceIndexUpdateType::Destroyed; });
	if (Component && !bDestroyed && ExclusionOwners.Contains(Component->GetOwner()))
	{
		RequestActorRebuild(Component->GetOwner());
	}
}

void AddExclusionOwner(const AActor* Owner)
{
	check(IsInGameThread());
	if (!Owner || !FApp::CanEverRender())
	{
		return;
	}
	// While bound, every instanced mesh builds relocation lists when it removes instances, so only bind it when needed.
	if (ExclusionOwners.IsEmpty())
	{
		InstancesChangedHandle = FInstancedStaticMeshDelegates::OnInstanceIndexUpdated.AddStatic(&OnInstancesChanged);
	}
	++ExclusionOwners.FindOrAdd(Owner);
}

void RemoveExclusionOwner(const AActor* Owner)
{
	check(IsInGameThread());
	int32* Count = Owner ? ExclusionOwners.Find(Owner) : nullptr;
	if (!Count)
	{
		return;
	}
	if (--*Count <= 0)
	{
		ExclusionOwners.Remove(Owner);
	}
	if (ExclusionOwners.IsEmpty())
	{
		FInstancedStaticMeshDelegates::OnInstanceIndexUpdated.Remove(InstancesChangedHandle);
		InstancesChangedHandle.Reset();
	}
}
}

class FGridSampleGrassModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("GridSampleGrass"));
		checkf(Plugin.IsValid(), TEXT("GridSampleGrass plugin descriptor not found; every shader in this module needs the /Plugin/GridSampleGrass mapping."));
		if (Plugin.IsValid())
		{
			AddShaderSourceDirectoryMapping(TEXT("/Plugin/GridSampleGrass"), FPaths::Combine(Plugin->GetBaseDir(), TEXT("Shaders")));
		}
		AppliedQuality = CVarGridSampleGrassQuality.GetValueOnAnyThread();
		CVarGridSampleGrassQuality.AsVariable()->SetOnChangedCallback(FConsoleVariableDelegate::CreateRaw(this, &FGridSampleGrassModule::OnQualityChanged));
#if !UE_BUILD_SHIPPING
		AppliedForceRing = CVarGridSampleGrassForceRing.GetValueOnAnyThread();
		CVarGridSampleGrassForceRing.AsVariable()->SetOnChangedCallback(FConsoleVariableDelegate::CreateRaw(this, &FGridSampleGrassModule::OnForceRingChanged));
#endif
		UActorComponent::GlobalCreatePhysicsDelegate.AddRaw(this, &FGridSampleGrassModule::OnLandscapeCollisionChanged);
		UActorComponent::GlobalDestroyPhysicsDelegate.AddRaw(this, &FGridSampleGrassModule::OnLandscapeCollisionChanged);
		FWorldDelegates::OnWorldCleanup.AddRaw(this, &FGridSampleGrassModule::OnWorldCleanup);
		FWorldDelegates::LevelAddedToWorld.AddRaw(this, &FGridSampleGrassModule::OnLevelAdded);
		FWorldDelegates::LevelRemovedFromWorld.AddRaw(this, &FGridSampleGrassModule::OnLevelRemoved);
		FCoreDelegates::OnEndFrame.AddRaw(this, &FGridSampleGrassModule::ProcessPendingUpdates);
#if WITH_EDITOR
		FWorldDelegates::OnPostWorldInitialization.AddRaw(this, &FGridSampleGrassModule::OnPostWorldInitialization);
		// This module loads at PostConfigInit, so GEditor does not exist yet to subscribe to.
		PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FGridSampleGrassModule::BindPreviewPlatformChanged);
#endif
	}

	virtual void ShutdownModule() override
	{
		CVarGridSampleGrassQuality.AsVariable()->SetOnChangedCallback(FConsoleVariableDelegate());
#if !UE_BUILD_SHIPPING
		CVarGridSampleGrassForceRing.AsVariable()->SetOnChangedCallback(FConsoleVariableDelegate());
#endif
		UActorComponent::GlobalCreatePhysicsDelegate.RemoveAll(this);
		UActorComponent::GlobalDestroyPhysicsDelegate.RemoveAll(this);
		FWorldDelegates::OnWorldCleanup.RemoveAll(this);
		FWorldDelegates::LevelAddedToWorld.RemoveAll(this);
		FWorldDelegates::LevelRemovedFromWorld.RemoveAll(this);
		FCoreDelegates::OnEndFrame.RemoveAll(this);
		FInstancedStaticMeshDelegates::OnInstanceIndexUpdated.Remove(GridSampleGrassExclusion::InstancesChangedHandle);
		GridSampleGrassExclusion::InstancesChangedHandle.Reset();
		GridSampleGrassExclusion::ExclusionOwners.Reset();
		GridSampleGrassExclusion::PendingCoverageWorlds.Reset();
		GridSampleGrassExclusion::FullRebuildWorlds.Reset();
		GridSampleGrassExclusion::DirtyActors.Reset();
		GridSampleGrassExclusion::PendingMovedWorlds.Reset();
		{
			FScopeLock Lock(&GridSampleGrassExclusion::WorkerMovedWorldsLock);
			GridSampleGrassExclusion::WorkerMovedWorlds.Reset();
			GridSampleGrassExclusion::WorkerDirtyActors.Reset();
		}
		GridSampleGrassExclusion::ForgetWorld(nullptr);
		GridSampleGrassExclusion::LastMovementRebuildSecondsByWorld.Reset();
		PendingHeightWorlds.Reset();
#if WITH_EDITOR
		ExclusionMeshesByWorld.Reset();
		FWorldDelegates::OnPostWorldInitialization.RemoveAll(this);
		for (const TPair<TWeakObjectPtr<UWorld>, FDelegateHandle>& Binding : LandscapeDataChangedHandles)
		{
			const ULandscapeSubsystem* Landscapes = Binding.Key.IsValid() ? Binding.Key->GetSubsystem<ULandscapeSubsystem>() : nullptr;
			if (Landscapes)
			{
				Landscapes->OnLandscapeProxyComponentDataChanged().Remove(Binding.Value);
			}
		}
		LandscapeDataChangedHandles.Reset();
		FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
		if (GEditor)
		{
			GEditor->OnPreviewShaderPlatformChanged().Remove(PreviewPlatformChangedHandle);
		}
		if (GEngine)
		{
			GEngine->OnActorMoved().RemoveAll(this);
			GEngine->OnLevelActorAdded().RemoveAll(this);
			GEngine->OnLevelActorDeleted().RemoveAll(this);
		}
		FCoreUObjectDelegates::OnObjectPropertyChanged.RemoveAll(this);
		FCoreUObjectDelegates::OnObjectTransacted.RemoveAll(this);
		FCoreUObjectDelegates::OnObjectsReplaced.RemoveAll(this);
#endif
		// Drop the view extension here, not in static destruction after the renderer is gone.
		FGridSampleGrassSceneRegistry::Get().ReleaseViewExtension_GameThread();
	}

private:
	/** Quality is baked into each proxy at creation, so a tier change must recreate them by re-registering. */
	void OnQualityChanged(IConsoleVariable* Variable)
	{
		const int32 NewQuality = Variable->GetInt();
		// Scalability re-applies every tier variable even when unchanged; only a real change is worth a rebuild.
		if (NewQuality == AppliedQuality)
		{
			return;
		}
		AppliedQuality = NewQuality;
		for (UGridSampleGrassComponent* Component : TObjectRange<UGridSampleGrassComponent>())
		{
			if (Component->IsRegistered())
			{
				Component->ReregisterComponent();
			}
		}
	}

	int32 AppliedQuality = 3;

#if !UE_BUILD_SHIPPING
	/** A forced ring funnels the whole field into one ring's bins, so capacities must be re-derived. */
	void OnForceRingChanged(IConsoleVariable* Variable)
	{
		const int32 NewForceRing = Variable->GetInt();
		if (NewForceRing == AppliedForceRing)
		{
			return;
		}
		AppliedForceRing = NewForceRing;
		for (UGridSampleGrassComponent* Component : TObjectRange<UGridSampleGrassComponent>())
		{
			if (Component->IsRegistered())
			{
				Component->ReregisterComponent();
			}
		}
	}

	int32 AppliedForceRing = -1;
#endif

	void OnWorldCleanup(UWorld* World, bool, bool)
	{
		GridSampleGrassExclusion::PendingCoverageWorlds.Remove(World);
		GridSampleGrassExclusion::PendingMovedWorlds.Remove(World);
		// Actors of this world, and any already destroyed, would otherwise wait in the dirty sets forever.
		const auto PruneActors = [World](TSet<TWeakObjectPtr<const AActor>>& Actors)
		{
			for (auto It = Actors.CreateIterator(); It; ++It)
			{
				if (!It->IsValid() || (*It)->GetWorld() == World)
				{
					It.RemoveCurrent();
				}
			}
		};
		PruneActors(GridSampleGrassExclusion::DirtyActors);
		{
			FScopeLock Lock(&GridSampleGrassExclusion::WorkerMovedWorldsLock);
			GridSampleGrassExclusion::WorkerMovedWorlds.Remove(World);
			PruneActors(GridSampleGrassExclusion::WorkerDirtyActors);
		}
		GridSampleGrassExclusion::LastMovementRebuildSecondsByWorld.Remove(World);
		GridSampleGrassExclusion::FullRebuildWorlds.Remove(World);
		GridSampleGrassExclusion::ForgetWorld(World);
		PendingHeightWorlds.Remove(World);
#if WITH_EDITOR
		ExclusionMeshesByWorld.Remove(World);
		FDelegateHandle LandscapeDataChangedHandle;
		if (LandscapeDataChangedHandles.RemoveAndCopyValue(World, LandscapeDataChangedHandle))
		{
			if (const ULandscapeSubsystem* Landscapes = World->GetSubsystem<ULandscapeSubsystem>())
			{
				Landscapes->OnLandscapeProxyComponentDataChanged().Remove(LandscapeDataChangedHandle);
			}
		}
#endif
	}

	/** Level events in worlds without grass need no work. */
	static bool HasGrassField(const UWorld* World)
	{
		for (const UGridSampleGrassComponent* Component : TObjectRange<UGridSampleGrassComponent>())
		{
			if (Component->GetWorld() == World)
			{
				return true;
			}
		}
		return false;
	}

	/** Rebuild exclusion actors once their level is visible, to catch meshes registered after their exclusion component. */
	void OnLevelAdded(ULevel* Level, UWorld* World)
	{
		if (!FApp::CanEverRender() || !Level || !World || !HasGrassField(World))
		{
			return;
		}
		for (const AActor* Actor : Level->Actors)
		{
			if (Actor && GridSampleGrassExclusion::ExclusionOwners.Contains(Actor))
			{
				GridSampleGrassExclusion::RequestActorRebuild(Actor);
			}
		}
		RefreshHeightsForLevel(*Level, World);
	}

	/** Refresh streamed Landscape here. Exclusion components request their own updates when they unregister. */
	void OnLevelRemoved(ULevel* Level, UWorld* World)
	{
		if (FApp::CanEverRender() && Level && World && HasGrassField(World))
		{
			RefreshHeightsForLevel(*Level, World);
		}
	}

	void RefreshHeightsForLevel(const ULevel& Level, const UWorld* World)
	{
		// Check the class directly because actors may already be marked invalid while their level is being removed.
		for (const AActor* Actor : Level.Actors)
		{
			if (Actor && Actor->IsA<ALandscapeProxy>())
			{
				RequestHeightRefresh(World);
				return;
			}
		}
	}

	void OnLandscapeCollisionChanged(UActorComponent* Component)
	{
		const ULandscapeHeightfieldCollisionComponent* Collision = Cast<ULandscapeHeightfieldCollisionComponent>(Component);
		const UWorld* World = Collision ? Collision->GetWorld() : nullptr;
		if (World && FApp::CanEverRender())
		{
			// Physics state delegates fire on the game thread, and the pending map is not thread safe.
			check(IsInGameThread());
			// Only fields whose exclusions reach this tile re-run their ground test.
			const FBox Bounds = Collision->Bounds.GetBox();
			PendingCollisionAreasByWorld.FindOrAdd(World).Add(FBox2f(FVector2f((float)Bounds.Min.X, (float)Bounds.Min.Y), FVector2f((float)Bounds.Max.X, (float)Bounds.Max.Y)));
		}
	}

	TMap<TWeakObjectPtr<const UWorld>, TArray<FBox2f>> PendingCollisionAreasByWorld;

	void RequestHeightRefresh(const UWorld* World)
	{
		// Physics, level and Landscape delegates all fire on the game thread, and PendingHeightWorlds is not thread safe.
		check(IsInGameThread());
		if (World && FApp::CanEverRender())
		{
			PendingHeightWorlds.Add(World);
		}
	}

	TSet<TWeakObjectPtr<const UWorld>> PendingHeightWorlds;

	/** Handle height and coverage requests in one component scan. Gather footprints once per world that needs coverage. */
	void ProcessPendingUpdates()
	{
		// Keep delayed movement requests so a prop that stops still gets its final exclusion update.
		{
			FScopeLock Lock(&GridSampleGrassExclusion::WorkerMovedWorldsLock);
			GridSampleGrassExclusion::PendingMovedWorlds.Append(GridSampleGrassExclusion::WorkerMovedWorlds);
			GridSampleGrassExclusion::WorkerMovedWorlds.Reset();
			GridSampleGrassExclusion::DirtyActors.Append(GridSampleGrassExclusion::WorkerDirtyActors);
			GridSampleGrassExclusion::WorkerDirtyActors.Reset();
		}
		const double NowSeconds = FPlatformTime::Seconds();
		if (!GridSampleGrassExclusion::PendingMovedWorlds.IsEmpty())
		{
			// A component unregistering during world cleanup can queue a world after OnWorldCleanup purged it.
			for (auto It = GridSampleGrassExclusion::LastMovementRebuildSecondsByWorld.CreateIterator(); It; ++It)
			{
				if (!It.Key().IsValid())
				{
					It.RemoveCurrent();
				}
			}
		}
		for (auto It = GridSampleGrassExclusion::PendingMovedWorlds.CreateIterator(); It; ++It)
		{
			const double* LastSeconds = GridSampleGrassExclusion::LastMovementRebuildSecondsByWorld.Find(*It);
			if (!LastSeconds || NowSeconds - *LastSeconds >= GridSampleGrassExclusion::MovementRebuildIntervalSeconds)
			{
				GridSampleGrassExclusion::PendingCoverageWorlds.Add(*It);
				GridSampleGrassExclusion::LastMovementRebuildSecondsByWorld.Add(*It, NowSeconds);
				It.RemoveCurrent();
			}
		}
		// Grass that is never drawn needs no exclusions. Keep the requests queued so they run once rendering turns on.
		if (!GridSampleGrassCVars::IsEnabled())
		{
			// Collision changes only mark their world for a refresh. Unchanged footprints keep their ground answers until the next height refill re-tests them.
			for (const TPair<TWeakObjectPtr<const UWorld>, TArray<FBox2f>>& Pair : PendingCollisionAreasByWorld)
			{
				GridSampleGrassExclusion::PendingCoverageWorlds.Add(Pair.Key);
			}
			PendingCollisionAreasByWorld.Reset();
			// Changed actors become one full rebuild of their world, so nothing piles up while grass stays off.
			for (const TWeakObjectPtr<const AActor>& WeakActor : GridSampleGrassExclusion::DirtyActors)
			{
				if (const UWorld* World = WeakActor.IsValid() ? WeakActor->GetWorld() : nullptr)
				{
					GridSampleGrassExclusion::FullRebuildWorlds.Add(World);
					GridSampleGrassExclusion::PendingCoverageWorlds.Add(World);
				}
			}
			GridSampleGrassExclusion::DirtyActors.Reset();
			return;
		}
		if ((GridSampleGrassExclusion::PendingCoverageWorlds.IsEmpty() && PendingHeightWorlds.IsEmpty() && PendingCollisionAreasByWorld.IsEmpty()) || IsGarbageCollecting() || UE::IsSavingPackage())
		{
			return;
		}
		// Requests made while processing belong to the next batch.
		const auto PendingWorlds = MoveTemp(GridSampleGrassExclusion::PendingCoverageWorlds);
		const auto FullWorlds = MoveTemp(GridSampleGrassExclusion::FullRebuildWorlds);
		const auto HeightWorlds = MoveTemp(PendingHeightWorlds);
		const auto CollisionAreasByWorld = MoveTemp(PendingCollisionAreasByWorld);
		for (const auto& World : PendingWorlds)
		{
			// This update already sees every current position.
			GridSampleGrassExclusion::PendingMovedWorlds.Remove(World);
		}
		TMap<const UWorld*, TArray<UGridSampleGrassComponent*>> ExclusionFieldsByWorld;
		for (UGridSampleGrassComponent* Component : TObjectRange<UGridSampleGrassComponent>())
		{
			const UWorld* World = Component->IsRegistered() ? Component->GetWorld() : nullptr;
			// A dedicated server inside the editor never draws, so its fields skip exclusions as well as heights.
			if (!World || World->GetNetMode() == NM_DedicatedServer)
			{
				continue;
			}
			if (HeightWorlds.Contains(World))
			{
				Component->RequestHeightRefresh();
			}
			if (const TArray<FBox2f>* CollisionAreas = CollisionAreasByWorld.Find(World))
			{
				Component->NotifyLandscapeCollisionChanged(*CollisionAreas);
			}
			if (PendingWorlds.Contains(World))
			{
				ExclusionFieldsByWorld.FindOrAdd(World).Add(Component);
			}
		}
		// Rebuild only the actors that changed, then every field keeps the footprints that reach it.
		for (const auto& WeakWorld : PendingWorlds)
		{
			const UWorld* World = WeakWorld.Get();
			TArray<TWeakObjectPtr<const AActor>> ChangedActors;
			for (auto It = GridSampleGrassExclusion::DirtyActors.CreateIterator(); It; ++It)
			{
				const AActor* Actor = It->Get();
				if (!Actor || Actor->GetWorld() == World)
				{
					ChangedActors.Add(*It);
					It.RemoveCurrent();
				}
			}
			const TArray<UGridSampleGrassComponent*>* Fields = ExclusionFieldsByWorld.Find(World);
			if (!World || !Fields)
			{
				// Without grass the footprints are not needed, and the first field rebuilds them all.
				if (World)
				{
					GridSampleGrassExclusion::ForgetWorld(World);
				}
				continue;
			}
#if WITH_EDITOR
			const GridSampleGrassExclusion::FFootprintsByActor& Footprints = GridSampleGrassExclusion::UpdateFootprints(World, FullWorlds.Contains(World), ChangedActors, &ExclusionMeshesByWorld.FindOrAdd(World));
#else
			const GridSampleGrassExclusion::FFootprintsByActor& Footprints = GridSampleGrassExclusion::UpdateFootprints(World, FullWorlds.Contains(World), ChangedActors);
#endif
			for (UGridSampleGrassComponent* Component : *Fields)
			{
				Component->RefreshExclusionsFromFootprints(Footprints);
			}
		}
	}

#if WITH_EDITOR
	void BindPreviewPlatformChanged()
	{
		if (GEditor)
		{
			PreviewPlatformChangedHandle = GEditor->OnPreviewShaderPlatformChanged().AddRaw(this, &FGridSampleGrassModule::OnPreviewPlatformChanged);
			GEditor->OnActorMoved().AddRaw(this, &FGridSampleGrassModule::OnExclusionActorChanged);
			GEditor->OnLevelActorAdded().AddRaw(this, &FGridSampleGrassModule::OnExclusionActorChanged);
			GEditor->OnLevelActorDeleted().AddRaw(this, &FGridSampleGrassModule::OnExclusionActorChanged);
			FCoreUObjectDelegates::OnObjectPropertyChanged.AddRaw(this, &FGridSampleGrassModule::OnExclusionPropertyChanged);
			FCoreUObjectDelegates::OnObjectTransacted.AddRaw(this, &FGridSampleGrassModule::OnExclusionTransacted);
			FCoreUObjectDelegates::OnObjectsReplaced.AddRaw(this, &FGridSampleGrassModule::OnExclusionObjectsReplaced);
		}
	}

	void OnExclusionObjectsReplaced(const TMap<UObject*, UObject*>& Replacements)
	{
		for (const auto& Pair : Replacements)
		{
			// Only the new object (Value) is used. The old object (Key) can return a world that was already destroyed after PIE.
			UObject* Replacement = Pair.Value;
			if (!Replacement)
			{
				continue;
			}
			// Footprints come from every mesh on an exclusion actor, so a replaced mesh component counts too.
			const AActor* Actor = GetEditedActor(Replacement);
			if (Replacement->IsA<UGridSampleGrassExclusionComponent>() || Replacement->IsA<UGridSampleGrassComponent>() || (Actor && Actor->FindComponentByClass<UGridSampleGrassExclusionComponent>()))
			{
				GridSampleGrassExclusion::RequestRebuild(Replacement->GetWorld());
			}
		}
	}

	void OnExclusionActorChanged(AActor* Actor)
	{
		if (const ALandscapeProxy* Landscape = Cast<ALandscapeProxy>(Actor))
		{
			RequestHeightRefresh(Landscape->GetWorld());
		}
		if (Actor && Actor->FindComponentByClass<UGridSampleGrassExclusionComponent>())
		{
			GridSampleGrassExclusion::RequestActorRebuild(Actor);
		}
	}

	/** Find the mesh being edited, including edits to its collision body. */
	static UStaticMesh* GetEditedStaticMesh(UObject* Object)
	{
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Object))
		{
			return Mesh;
		}
		return Cast<UBodySetup>(Object) ? Object->GetTypedOuter<UStaticMesh>() : nullptr;
	}

	/** The edited actor, or the actor that owns the edited component. */
	static AActor* GetEditedActor(UObject* Object)
	{
		AActor* Actor = Cast<AActor>(Object);
		return (Actor || !Object) ? Actor : Object->GetTypedOuter<AActor>();
	}

	/** Use the mesh list from the footprint scan to rebuild only worlds whose exclusions use this mesh. */
	void RequestRebuildForMesh(UStaticMesh* Mesh)
	{
		for (const auto& Pair : ExclusionMeshesByWorld)
		{
			if (Pair.Value.Contains(Mesh))
			{
				GridSampleGrassExclusion::RequestRebuild(Pair.Key.Get());
			}
		}
	}

	void OnExclusionPropertyChanged(UObject* Object, FPropertyChangedEvent& Event)
	{
		if (UStaticMesh* Mesh = GetEditedStaticMesh(Object))
		{
			// Wait until the edit is committed instead of rebuilding during a slider drag.
			if (!(Event.ChangeType & EPropertyChangeType::Interactive))
			{
				RequestRebuildForMesh(Mesh);
			}
		}
		else if (Object)
		{
			OnExclusionActorChanged(GetEditedActor(Object));
		}
	}

	void OnExclusionTransacted(UObject* Object, const FTransactionObjectEvent&)
	{
		// Collision edits record undo changes on the body setup, so listen for those too.
		if (UStaticMesh* Mesh = GetEditedStaticMesh(Object))
		{
			RequestRebuildForMesh(Mesh);
			return;
		}
		const AActor* Actor = GetEditedActor(Object);
		if (const ALandscapeProxy* Landscape = Cast<ALandscapeProxy>(Actor))
		{
			RequestHeightRefresh(Landscape->GetWorld());
		}
		if (Actor && (Actor->FindComponentByClass<UGridSampleGrassExclusionComponent>() || Object->IsA<UGridSampleGrassExclusionComponent>() || Actor->FindComponentByClass<UGridSampleGrassComponent>()))
		{
			GridSampleGrassExclusion::RequestRebuild(Actor->GetWorld());
		}
	}

	/** Sculpting changes the heightmap without a streaming or physics event, so listen for the Landscape's own change event. */
	void OnPostWorldInitialization(UWorld* World, const UWorld::InitializationValues)
	{
		if (const ULandscapeSubsystem* Landscapes = World ? World->GetSubsystem<ULandscapeSubsystem>() : nullptr)
		{
			// A world can initialize again without a cleanup in between, so drop the old binding first.
			FDelegateHandle PreviousHandle;
			if (LandscapeDataChangedHandles.RemoveAndCopyValue(World, PreviousHandle))
			{
				Landscapes->OnLandscapeProxyComponentDataChanged().Remove(PreviousHandle);
			}
			LandscapeDataChangedHandles.Add(World, Landscapes->OnLandscapeProxyComponentDataChanged().AddRaw(this, &FGridSampleGrassModule::OnLandscapeDataChanged));
		}
	}

	void OnLandscapeDataChanged(ALandscapeProxy* Proxy, const FLandscapeProxyComponentDataChangedParams&)
	{
		if (Proxy)
		{
			RequestHeightRefresh(Proxy->GetWorld());
		}
	}

	void OnPreviewPlatformChanged(EShaderPlatform)
	{
		for (UGridSampleGrassComponent* Component : TObjectRange<UGridSampleGrassComponent>())
		{
			if (Component->IsRegistered())
			{
				Component->ReregisterComponent();
			}
		}
	}

	TMap<TWeakObjectPtr<const UWorld>, TSet<TWeakObjectPtr<UStaticMesh>>> ExclusionMeshesByWorld;
	TMap<TWeakObjectPtr<UWorld>, FDelegateHandle> LandscapeDataChangedHandles;
	FDelegateHandle PostEngineInitHandle;
	FDelegateHandle PreviewPlatformChangedHandle;
#endif
};

IMPLEMENT_MODULE(FGridSampleGrassModule, GridSampleGrass)
