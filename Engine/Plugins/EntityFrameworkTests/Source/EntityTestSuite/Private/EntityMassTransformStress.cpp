// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreGlobals.h"

#if !UE_BUILD_SHIPPING

#include "Assets/AssetTypes.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "HAL/IConsoleManager.h"
#include "Mass/EntityView.h"
#include "Math/UnrealMathUtility.h"
#include "MeshEntityComponent.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SimulationEntity.h"
#include "Templates/UniquePtr.h"
#include "TransformEntityComponent.h"
#include "UObject/WeakObjectPtrTemplates.h"

/**
 * Debug stress harness for the SceneGraph -> Mass transform publication path (UE-388059).
 *
 * SceneGraph.Mass.TransformStress.Start [Count=1000] [RadiusCm=5000] [RadPerSec=1] [ChildrenPerEntity=0]
 *   spawns Count entities with a transform_component and a collidable cube mesh_component under the world's
 *   root simulation entity and orbits them every frame (each on its own ring fraction of RadiusCm), driving
 *   transform_component::SetGlobalFTransform -> OnTransformUpdated -> UE::SceneGraphAPI::Mass::MarkTransformDirty.
 *   The mesh gives the Mass entity render-state fragments and, with collision, navigation relevance, so the
 *   TransformChanged consumers (render-state, ISM, and navigation processors) do real work per publication.
 *   ChildrenPerEntity additionally parents that many identical entities (fixed local offset) under every mover:
 *   only the mover is driven, so each child publishes through the dependent-transform propagation
 *   (parent TransformChanged signal -> child UpdateTransforms node), where the dependent-connector scan the flat
 *   movers never exercise does real work. Count is reduced when Count * (1 + ChildrenPerEntity) would exceed the cap.
 * SceneGraph.Mass.TransformStress.Stop
 *   despawns the entities and stops the movement.
 *
 * For the full consumer coverage, set BEFORE starting (the harness warns when they are off):
 *   SceneGraph.MassRenderingEnabled=true (mesh components use the Mass implementation -> FMassStaticMeshFragment)
 *   SceneGraph.EnableBodyInstancesInitializationInMass=true (collision -> FMassPhysicsCollisionSettingsFragment -> navigation relevance)
 *
 * Combine with SceneGraph.Mass.DeferTransformPublication to A/B the batched flush against the legacy per-entity
 * publication in a single build (compare the SceneGraphMass::* and UMassSignalSubsystem::SignalEntities trace scopes).
 */
namespace UE::SceneGraph::TransformStress
{
static constexpr int32 DefaultEntityCount = 1000;
static constexpr int32 MaxEntityCount = 200000;
static constexpr int32 MaxChildrenPerEntity = 64;
static constexpr double MaxOrbitRadiusCm = 100000.0;
static constexpr double MaxAngularSpeedRadPerSec = 100.0;
static constexpr double DefaultOrbitRadiusCm = 5000.0;
static constexpr double DefaultAngularSpeedRadPerSec = 1.0;

/** Fraction of the orbit radius used by the innermost ring; entities spread evenly from there to the full radius. */
static constexpr double InnerRingRadiusFraction = 0.25;

/** Base radius of the fixed local-offset ring children sit on around their mover. */
static constexpr double ChildLocalOffsetCm = 150.0;

/** Prebuilt engine asset with a query-enabled, Pawn-blocking body setup, satisfying the navigation relevance gates. */
static const TCHAR* StressMeshAssetPath = TEXT("/Engine/BasicShapes/Cube.Cube");

struct FState
{
	TWeakObjectPtr<UWorld> World;
	TArray<TWeakObjectPtr<verse::entity>> Entities;
	/** Child entities parented under the movers; never driven directly, they publish through transform propagation. Removed with their parent. */
	TArray<TWeakObjectPtr<verse::entity>> ChildEntities;
	TArray<TWeakObjectPtr<verse::transform_component>> Components;
	double OrbitRadiusCm = DefaultOrbitRadiusCm;
	double AngularSpeedRadPerSec = DefaultAngularSpeedRadPerSec;
	double AngleRad = 0.0;
	/**
	 * True when Start flipped SceneGraph.CreateMassEntityOverride from false to true (write verified via GetBool -
	 * a higher-priority setter rejects it silently); the release writes it back to false.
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

static void TickMovers(UWorld* World, ELevelTick /*TickType*/, float DeltaSeconds)
{
	if (!GState.IsValid() || World != GState->World.Get())
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphTransformStress::Tick);

	GState->AngleRad += GState->AngularSpeedRadPerSec * DeltaSeconds;

	const int32 Count = GState->Components.Num();
	for (int32 Index = 0; Index < Count; ++Index)
	{
		verse::transform_component* Component = GState->Components[Index].Get();
		if (Component == nullptr)
		{
			continue;
		}

		// Every entity gets a distinct phase and ring so each one moves every frame and the set stays spatially spread.
		const double PhaseRad = GState->AngleRad + (UE_DOUBLE_TWO_PI * Index) / Count;
		const double RingFraction = (Count > 1) ? (InnerRingRadiusFraction + (1.0 - InnerRingRadiusFraction) * Index / (Count - 1)) : 1.0;
		const double RingRadiusCm = GState->OrbitRadiusCm * RingFraction;
		const FVector Location(RingRadiusCm * FMath::Cos(PhaseRad), RingRadiusCm * FMath::Sin(PhaseRad), 0.0);
		Component->SetGlobalFTransform(FTransform(Location));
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
		OutputDevice.Log(TEXT("SceneGraph transform stress is not running."));
		return;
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
		OutputDevice.Logf(TEXT("SceneGraph transform stress stopped, removed %d entities (children go with their parent)."), RemovedCount);
		ReleaseStressState();
	}
	else
	{
		// Keep only the failures so another Stop can retry them; movement stops either way.
		GState->Entities = MoveTemp(FailedEntities);
		GState->ChildEntities.Reset();
		GState->Components.Reset();
		OutputDevice.Logf(TEXT("SceneGraph transform stress stopped, removed %d entities but %d failed to detach - run Stop again to retry those."), RemovedCount, GState->Entities.Num());
	}
}

/**
 * Creates one stress entity under Parent, with a transform_component (returned) and, when the mesh is available,
 * a collidable cube mesh_component. Returns nullptr when the entity could not be created.
 */
static verse::transform_component* CreateStressEntityUnder(TNotNull<verse::entity*> Parent, UStaticMesh* StressMesh, verse::entity*& OutEntity)
{
	OutEntity = Parent->CreateEntityNative();
	if (OutEntity == nullptr)
	{
		return nullptr;
	}

	// Components are constructed detached and configured before the batched add so their initialization
	// (which picks the mesh implementation and contributes the Mass composition) sees the final setup.
	TArray<TNotNull<verse::component*>, TInlineAllocator<2>> ComponentsToAdd;

	verse::transform_component* TransformComponent = NewObject<verse::transform_component>(OutEntity, NAME_None, RF_Transient);
	ComponentsToAdd.Add(TransformComponent);

	if (StressMesh != nullptr)
	{
		verse::mesh_component* MeshComponent = NewObject<verse::mesh_component>(OutEntity, NAME_None, RF_Transient);
		verse::mesh* MeshAsset = NewObject<verse::mesh>(MeshComponent, NAME_None, RF_Transient);
		MeshAsset->SetAssetPath(StressMeshAssetPath);
		MeshComponent->Mesh.Init(MeshAsset, MeshComponent);
		// Collidable, Queryable, and CanAffectNavigation default to true; the cube's body setup provides
		// the query-enabled Pawn-blocking profile the navigation relevance check requires.
		ComponentsToAdd.Add(MeshComponent);
	}

	OutEntity->AddComponentsNative(ComponentsToAdd);

	// Adding components while the entity is already in the scene leaves their Mass contribution pending
	// (the reentrance state during AddComponent defeats the late-creation branch in GetOrCreateState),
	// so touch the state again now that the add completed, which advances the aggregator to the owning entity's current state.
	UE::SceneGraphAPI::Mass::GetOrCreateMassState(OutEntity);
	return TransformComponent;
}

static void StartStress(const TArray<FString>& Args, UWorld* World, FOutputDevice& OutputDevice)
{
	if (World == nullptr)
	{
		OutputDevice.Log(ELogVerbosity::Error, TEXT("SceneGraph transform stress requires a world."));
		return;
	}

	// Validate before tearing anything down: a Start that cannot succeed must not kill a run already in progress.
	verse::simulation_entity* RootEntity = ASimulationEntity::GetRootSimulationEntity(World);
	if (RootEntity == nullptr)
	{
		OutputDevice.Log(ELogVerbosity::Error, TEXT("SceneGraph transform stress: no root simulation entity in this world."));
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
				TEXT("SceneGraph transform stress: abandoning %d entities that failed to detach; they stay in the scene untracked."), GState->Entities.Num());
			ReleaseStressState();
		}
	}

	// The harness exists to exercise the SceneGraph -> Mass publication, so force Mass entity creation
	// on when the project runs with Mass entity creation disabled. Reset by ReleaseStressState.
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
				? TEXT("SceneGraph transform stress: Mass entity creation was disabled; enabling SceneGraph.CreateMassEntityOverride while the stress runs.")
				: TEXT("SceneGraph transform stress: could not enable SceneGraph.CreateMassEntityOverride - it is set at a higher priority."));
		}
	}

	// The consumer-side coverage depends on these; warn instead of forcing since they change project-wide behavior
	// and must be set before the components initialize.
	const auto IsCVarEnabled = [](const TCHAR* Name)
	{
		const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
		return Variable != nullptr && Variable->GetBool();
	};
	if (!IsCVarEnabled(TEXT("SceneGraph.MassRenderingEnabled")))
	{
		OutputDevice.Log(ELogVerbosity::Warning,
			TEXT("SceneGraph transform stress: SceneGraph.MassRenderingEnabled is false - mesh components will use the non-Mass implementation,"
				" so no render-state fragments and no navigation relevance."));
	}
	if (!IsCVarEnabled(TEXT("SceneGraph.EnableBodyInstancesInitializationInMass")))
	{
		OutputDevice.Log(ELogVerbosity::Warning,
			TEXT("SceneGraph transform stress: SceneGraph.EnableBodyInstancesInitializationInMass is false - no collision settings fragment,"
				" so the navigation processors will ignore the entities."));
	}

	// Preload once so per-entity component initialization does not pay a synchronous asset load.
	UStaticMesh* StressMesh = LoadObject<UStaticMesh>(nullptr, StressMeshAssetPath);
	if (StressMesh == nullptr)
	{
		OutputDevice.Logf(ELogVerbosity::Warning,
			TEXT("SceneGraph transform stress: failed to load '%s'; continuing with transform-only entities."), StressMeshAssetPath);
	}

	const int32 ChildrenPerEntity = FMath::Clamp((Args.Num() > 3) ? FCString::Atoi(*Args[3]) : 0, 0, MaxChildrenPerEntity);
	// The cap bounds the TOTAL entity count, so requesting children shrinks the allowed mover count.
	const int32 MaxMoverCount = FMath::Max(1, MaxEntityCount / (1 + ChildrenPerEntity));
	const int32 EntityCount = FMath::Clamp((Args.Num() > 0) ? FCString::Atoi(*Args[0]) : DefaultEntityCount, 1, MaxMoverCount);

	GState = MakeUnique<FState>();
	GState->World = World;
	GState->bEnabledCreateMassEntityOverride = bEnabledCreateMassEntityOverride;
	// Checked for finiteness, then clamped: "nan" and "inf" parse cleanly and would otherwise be published as entity transforms.
	const double ParsedRadiusCm = (Args.Num() > 1) ? FCString::Atod(*Args[1]) : DefaultOrbitRadiusCm;
	const double ParsedSpeedRadPerSec = (Args.Num() > 2) ? FCString::Atod(*Args[2]) : DefaultAngularSpeedRadPerSec;
	GState->OrbitRadiusCm = FMath::IsFinite(ParsedRadiusCm) ? FMath::Clamp(ParsedRadiusCm, 0.0, MaxOrbitRadiusCm) : DefaultOrbitRadiusCm;
	GState->AngularSpeedRadPerSec = FMath::IsFinite(ParsedSpeedRadPerSec)
		? FMath::Clamp(ParsedSpeedRadPerSec, -MaxAngularSpeedRadPerSec, MaxAngularSpeedRadPerSec)
		: DefaultAngularSpeedRadPerSec;
	GState->Entities.Reserve(EntityCount);
	GState->ChildEntities.Reserve(EntityCount * ChildrenPerEntity);
	GState->Components.Reserve(EntityCount);

	for (int32 Index = 0; Index < EntityCount; ++Index)
	{
		verse::entity* Entity = nullptr;
		verse::transform_component* TransformComponent = CreateStressEntityUnder(RootEntity, StressMesh, Entity);
		if (TransformComponent == nullptr)
		{
			break;
		}

		GState->Entities.Add(Entity);
		GState->Components.Add(TransformComponent);

		for (int32 ChildIndex = 0; ChildIndex < ChildrenPerEntity; ++ChildIndex)
		{
			verse::entity* ChildEntity = nullptr;
			verse::transform_component* ChildTransformComponent = CreateStressEntityUnder(Entity, StressMesh, ChildEntity);
			if (ChildTransformComponent == nullptr)
			{
				break;
			}

			// Fixed local offset: a child's global transform changes only because its parent moved, so every child
			// publication flows through the dependent-transform propagation the flat movers never exercise.
			const double ChildAngleRad = (UE_DOUBLE_TWO_PI * ChildIndex) / ChildrenPerEntity;
			const double ChildRingRadiusCm = ChildLocalOffsetCm * (1.0 + static_cast<double>(ChildIndex) / 8.0);
			ChildTransformComponent->SetLocalFTransform(
				FTransform(FVector(ChildRingRadiusCm * FMath::Cos(ChildAngleRad), ChildRingRadiusCm * FMath::Sin(ChildAngleRad), ChildLocalOffsetCm)));

			GState->ChildEntities.Add(ChildEntity);
		}
	}

	GState->TickHandle = FWorldDelegates::OnWorldTickStart.AddStatic(&TickMovers);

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

	int32 MassEntityCount = 0;
	const auto CountLiveMassEntities = [&MassEntityCount](const TArray<TWeakObjectPtr<verse::entity>>& List)
	{
		for (const TWeakObjectPtr<verse::entity>& WeakEntity : List)
		{
			const verse::entity* Entity = WeakEntity.Get();
			if (Entity != nullptr && UE::SceneGraphAPI::Mass::GetEntityView(Entity).IsValid())
			{
				++MassEntityCount;
			}
		}
	};
	CountLiveMassEntities(GState->Entities);
	CountLiveMassEntities(GState->ChildEntities);

	OutputDevice.Logf(TEXT("SceneGraph transform stress started: %d movers orbiting at radius %.0f cm, %.2f rad/s, plus %d propagated children; %d have a live Mass entity.")
		, GState->Components.Num()
		, GState->OrbitRadiusCm
		, GState->AngularSpeedRadPerSec
		, GState->ChildEntities.Num()
		, MassEntityCount);

	if (MassEntityCount == 0)
	{
		OutputDevice.Log(ELogVerbosity::Error,
			TEXT("SceneGraph transform stress: no entity has a Mass representation, so the Mass publication path will no-op."
				" Run in PIE or -game with SceneGraph.CreateMassEntityOverride enabled."));
	}
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdTransformStressStart(
	TEXT("SceneGraph.Mass.TransformStress.Start"),
	TEXT("Spawns SceneGraph entities with a transform component and a collidable cube mesh, moving them every frame to stress the SceneGraph -> Mass transform publication."
		"\nChildrenPerEntity parents that many extra entities under every mover, publishing through the dependent-transform propagation instead of a direct move."
		"\nUsage: SceneGraph.Mass.TransformStress.Start [Count=1000] [RadiusCm=5000] [RadPerSec=1] [ChildrenPerEntity=0]"),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&StartStress));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdTransformStressStop(
	TEXT("SceneGraph.Mass.TransformStress.Stop"),
	TEXT("Stops the SceneGraph transform stress and despawns its entities."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& /*Args*/, UWorld* /*World*/, FOutputDevice& OutputDevice)
		{
			StopStress(OutputDevice);
		}));

} // namespace UE::SceneGraph::TransformStress

#endif // !UE_BUILD_SHIPPING
