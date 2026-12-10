// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AI/MassEngineNavigationProcessors.h"

#include "AI/MassEngineNavigationUtils.h"
#include "Engine/StaticMesh.h"
#include "Mass/Commands.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityView.h"
#include "MassEndOfFrameSubsystem.h"
#include "MassEngineTypes.h"
#include "Mass/ExecutionContext.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Physics/MassEnginePhysicsFragments.h"
#include "MassSignalSubsystem.h"

#include "AI/NavigationSystemBase.h"
#include "AI/Navigation/NavigationElement.h"
#include "HAL/IConsoleManager.h"
#if WITH_EDITOR
#include "AssetCompilingManager.h"
#endif // WITH_EDITOR

// Helper

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassEngineNavigationProcessors)

namespace UE::NavigationRelevant
{
using UE::Mass::Navigation::ConfigureNavigationElement;
using UE::Mass::Navigation::IsNavigationRelevant;

// When enabled, a moving entity is removed from the navmesh while it moves and only (re)added once it has
// settled, so continuous motion does not rebuild navigation every frame.
// This is a "start up switch", only valid change are before initialization. 
static bool bThrottleNavigationDirtyUpdates = true;
static FAutoConsoleVariableRef CVarThrottleNavigationDirtyUpdates(
	TEXT("mass.navigation.ThrottleDirtyUpdates"),
	bThrottleNavigationDirtyUpdates,
	TEXT("When true, a moving entity is removed from the navmesh while it moves and re-added once it settles, instead of rebuilding navigation on every transform change."));

// Movement past which a settled entity is considered to have changed its navigation footprint enough to update.
static float NavigationDirtyDistanceThreshold = 50.f; // cm
static FAutoConsoleVariableRef CVarNavigationDirtyDistanceThreshold(
	TEXT("mass.navigation.DirtyDistanceThreshold"),
	NavigationDirtyDistanceThreshold,
	TEXT("Distance (cm) a settled entity must move before its navigation footprint is updated."));

static float NavigationDirtyRotationThresholdDeg = 15.f; // degrees
static FAutoConsoleVariableRef CVarNavigationDirtyRotationThresholdDeg(
	TEXT("mass.navigation.DirtyRotationThresholdDeg"),
	NavigationDirtyRotationThresholdDeg,
	TEXT("Rotation (degrees) a settled entity must turn before its navigation footprint is updated."));

static float NavigationDirtyScaleThreshold = 0.1f; // per-axis absolute
static FAutoConsoleVariableRef CVarNavigationDirtyScaleThreshold(
	TEXT("mass.navigation.DirtyScaleThreshold"),
	NavigationDirtyScaleThreshold,
	TEXT("Per-axis scale change a settled entity must make before its navigation footprint is updated."));

// Speed at or above which the entity counts as moving and is kept out of the navmesh.
static float NavigationMovingSpeedThreshold = 7.f; // cm/s
static FAutoConsoleVariableRef CVarNavigationMovingSpeedThreshold(
	TEXT("mass.navigation.MovingSpeedThreshold"),
	NavigationMovingSpeedThreshold,
	TEXT("Speed (cm/s) at or above which an entity is treated as moving and kept out of the navmesh."));

// Minimum per-sample displacement for a move to count as motion. Filters physics jitter at rest, which the
// position-difference speed estimate (we have no velocity fragment) would otherwise read as a high speed.
// A settled ISM group registers again once its pivot moves this far from its registered pose.
static float NavigationJitterDistanceThreshold = 1.f; // cm
static FAutoConsoleVariableRef CVarNavigationJitterDistanceThreshold(
	TEXT("mass.navigation.JitterDistanceThreshold"),
	NavigationJitterDistanceThreshold,
	TEXT("Minimum per-sample displacement (cm) for a move to count as motion, filtering rest jitter.")
	TEXT(" A settled ISM group registers again once its pivot moves this far from its registered pose."));

// Rotation a settled ISM group must make away from its registered pose to register again, as the jitter distance does for its pivot.
static float NavigationJitterRotationThresholdDeg = 0.1f; // degrees
static FAutoConsoleVariableRef CVarNavigationJitterRotationThresholdDeg(
	TEXT("mass.navigation.JitterRotationThresholdDeg"),
	NavigationJitterRotationThresholdDeg,
	TEXT("Minimum rotation (degrees) away from its registered pose for a settled ISM group to register again, filtering rest jitter."));

// Time without a qualifying move after which a settled entity is (re)added to the navmesh.
static float NavigationSettleDelaySeconds = 2.f;
static FAutoConsoleVariableRef CVarNavigationSettleDelaySeconds(
	TEXT("mass.navigation.SettleDelaySeconds"),
	NavigationSettleDelaySeconds,
	TEXT("Time (s) without a qualifying move after which a settled entity is re-added to the navmesh."));

// Internal signal this processor schedules on itself to re-evaluate an entity once it has stopped moving.
const FName NavigationSettleSignalName(TEXT("NavigationSettleCheck"));

#if WITH_EDITOR
// Internal signal raised on the evaluated entities whose mesh finished an asynchronous build, which changes no fragment.
const FName NavigationMeshCompiledSignalName(TEXT("NavigationMeshCompiled"));
#endif // WITH_EDITOR

// The throttle serves entities in continuous motion, which only a game world simulates.
// Its settle signal is delivered by UMassSignalSubsystem's tick, which an editor world does not run.
// A paused game world keeps the throttle, and its settle signals are delivered once it is unpaused.
static bool ShouldThrottleNavigationDirtyUpdates(const TNotNull<const UWorld*> World)
{
	return bThrottleNavigationDirtyUpdates && World->IsGameWorld();
}

static bool HasSettingsChangedSignal(TConstArrayView<FName> Signals)
{
#if WITH_EDITOR
	// A build changes what the mesh exports and whether it is relevant, as a mesh swap does.
	if (Signals.Contains(NavigationMeshCompiledSignalName))
	{
		return true;
	}
#endif // WITH_EDITOR
	return Signals.Contains(UE::Mass::Signals::MeshChanged) || Signals.Contains(UE::Mass::Signals::CollisionSettingsChanged);
}

// Returns true if the transform moved, turned or scaled past any of the thresholds since the last dirtied transform.
static bool HasMovedPastThresholds(
	const FTransform& NewTransform,
	const FTransform& LastDirtiedTransform,
	const double DistanceThreshold,
	const double RotationThresholdDeg,
	const double ScaleTolerance)
{
	if ((NewTransform.GetLocation() - LastDirtiedTransform.GetLocation()).SizeSquared() >= FMath::Square(DistanceThreshold))
	{
		return true;
	}

	const double DeltaRotationDeg = FMath::RadiansToDegrees(NewTransform.GetRotation().AngularDistance(LastDirtiedTransform.GetRotation()));
	if (DeltaRotationDeg >= RotationThresholdDeg)
	{
		return true;
	}

	return !NewTransform.GetScale3D().Equals(LastDirtiedTransform.GetScale3D(), ScaleTolerance);
}

// Returns true if the entity moved far enough from the last dirtied transform to warrant a navigation update.
static bool HasMovedEnoughToDirtyNavigation(const FTransform& NewTransform, const FTransform& LastDirtiedTransform)
{
	return HasMovedPastThresholds(NewTransform, LastDirtiedTransform, NavigationDirtyDistanceThreshold, NavigationDirtyRotationThresholdDeg, NavigationDirtyScaleThreshold);
}

// Returns true if a settled entity's transform left the rest floor around the last dirtied transform.
static bool HasMovedPastRestFloor(const FTransform& NewTransform, const FTransform& LastDirtiedTransform)
{
	return HasMovedPastThresholds(NewTransform, LastDirtiedTransform, NavigationJitterDistanceThreshold, NavigationJitterRotationThresholdDeg, UE_KINDA_SMALL_NUMBER);
}

static FConstSharedStruct GetDefaultNavigationRelevantParameters(FMassEntityManager& EntityManager)
{
	// @todo: hardcoded for now but should use some default settings and eventually add dedicated component to override settings
	FMassNavigationRelevantParameters Parameters;
	Parameters.bFillCollisionUnderneathForNavData = false;
	return EntityManager.GetOrCreateConstSharedFragment(Parameters);
}

// Registers or updates the element of a relevant entity in place and seeds the throttle baseline.
static void RegisterNavigationElement(
	FMassEntityManager& EntityManager,
	UWorld* World,
	const FMassEntityHandle EntityHandle,
	const FMassStaticMeshFragment& MeshFragment,
	const FTransformFragment& TransformFragment,
	const FMassNavigationRelevantParameters& Parameters,
	const FMassRenderISMFragment* GroupInstances,
	const double NowSeconds,
	FMassNavigationRelevantFragment& InOutNavigationRelevantFragment)
{
	FNavigationElement Element(*EntityManager.GetOwner(), EntityHandle.AsNumber());
	ConfigureNavigationElement(EntityManager, MeshFragment, TransformFragment, Parameters, GroupInstances, Element);

	// @todo The registration fails while the navigation system is static (UNavigationSystemV1::IsNavigationSystemStatic),
	//       yet the entity is tagged as evaluated and never retried.
	InOutNavigationRelevantFragment.RegisterOrUpdate(World, MoveTemp(Element));

	const FTransform& EntityTransform = TransformFragment.GetTransform();
	InOutNavigationRelevantFragment.LastDirtiedTransform = EntityTransform;
	InOutNavigationRelevantFragment.LastSampledLocation = EntityTransform.GetLocation();
	InOutNavigationRelevantFragment.LastSampledTimeSeconds = NowSeconds;
}

// Adds the navigation fragment and, unless the entity authored its own, the default parameters.
// The evaluated tag goes along when asked.
template<typename... TTags>
static void DeferNavigationRelevantFragmentAddition(FMassExecutionContext& Context, const FMassEntityHandle EntityHandle, const bool bHasAuthoredParameters
	, const FConstSharedStruct& DefaultParametersSharedFragment)
{
	if (bHasAuthoredParameters)
	{
		Context.Defer().AddElements<FMassNavigationRelevantFragment, TTags...>(EntityHandle);
		return;
	}

	FMassArchetypeSharedFragmentValues SharedValues;
	SharedValues.Add(DefaultParametersSharedFragment);
	// No fragment payload: the archetype move default-initializes the fragment the registration fills in.
	Context.Defer().AddElementsWithSharedFragments<FMassNavigationRelevantFragment, TTags...>(EntityHandle, MoveTemp(SharedValues));
}

// Queues the element registration of an entity whose navigation fragment is added by a command of the same flush.
// The command runs in the last group of the flush and skips an entity that is destroyed or lost a required fragment by then.
static void DeferNavigationElementRegistration(
	FMassExecutionContext& Context,
	const FMassEntityHandle EntityHandle,
	const double NowSeconds)
{
	auto RegisterElement = [EntityHandle, NowSeconds](FMassEntityManager& EntityManager)
		{
			const UObject* EntityManagerOwner = EntityManager.GetOwner();
			UWorld* World = EntityManager.GetWorld();
			if (EntityManagerOwner == nullptr || World == nullptr)
			{
				return;
			}

			// Unset for a stale handle.
			const FMassEntityView EntityView = FMassEntityView::TryMakeView(EntityManager, EntityHandle);
			if (!EntityView.IsSet())
			{
				return;
			}

			FMassNavigationRelevantFragment* NavigationRelevantFragment = EntityView.GetFragmentDataPtr<FMassNavigationRelevantFragment>();
			const FTransformFragment* TransformFragment = EntityView.GetFragmentDataPtr<FTransformFragment>();
			const FMassStaticMeshFragment* MeshFragment = EntityView.GetConstSharedFragmentDataPtr<FMassStaticMeshFragment>();
			const FMassNavigationRelevantParameters* Parameters = EntityView.GetConstSharedFragmentDataPtr<FMassNavigationRelevantParameters>();

			// Null for an element the entity no longer carries.
			if (NavigationRelevantFragment == nullptr
				|| TransformFragment == nullptr
				|| MeshFragment == nullptr
				|| Parameters == nullptr)
			{
				return;
			}

			RegisterNavigationElement(EntityManager, World, EntityHandle, *MeshFragment, *TransformFragment, *Parameters
				, EntityView.GetFragmentDataPtr<FMassRenderISMFragment>(), NowSeconds, *NavigationRelevantFragment);
		};

	Context.Defer().PushCommand<FMassDeferredCommand<EMassCommandOperationType::None>>(MoveTemp(RegisterElement));
}

#if WITH_EDITOR
// Raises NavigationMeshCompiledSignalName on the evaluated entities using one of the compiled meshes.
// An entity not evaluated yet needs no signal: UMassNavigationElementProcessor leaves it untagged while its mesh compiles.
// Game thread only, where FAssetCompilingManager broadcasts.
// Deferred to the next flush while Mass processes, since a build waited on from inside a processor completes there.
static void SignalEntitiesOfCompiledMeshes(const TWeakPtr<FMassEntityManager>& WeakEntityManager, const TWeakObjectPtr<UMassSignalSubsystem>& WeakSignalSubsystem
	, TConstArrayView<FAssetCompileData> CompiledAssets)
{
	if (!IsInGameThread())
	{
		return;
	}

	TSet<TWeakObjectPtr<const UStaticMesh>> CompiledMeshes;
	for (const FAssetCompileData& CompileData : CompiledAssets)
	{
		if (const UStaticMesh* Mesh = Cast<UStaticMesh>(CompileData.Asset.Get()))
		{
			CompiledMeshes.Add(Mesh);
		}
	}
	const TSharedPtr<FMassEntityManager> EntityManager = WeakEntityManager.Pin();
	if (CompiledMeshes.IsEmpty() || !EntityManager.IsValid())
	{
		return;
	}

	auto SignalEntities = [CompiledMeshes = MoveTemp(CompiledMeshes), WeakSignalSubsystem](FMassEntityManager& InEntityManager)
		{
			UMassSignalSubsystem* SignalSubsystem = WeakSignalSubsystem.Get();
			if (SignalSubsystem == nullptr)
			{
				return;
			}

			FMassEntityQuery Query(InEntityManager.AsShared());
			Query.AddConstSharedRequirement<FMassStaticMeshFragment>();
			Query.AddTagRequirement<FMassNavigationEvaluatedTag>(EMassFragmentPresence::All);
			// Chunks are split by shared fragment value, so one test per chunk finds every entity using a compiled mesh.
			Query.SetChunkFilter([&CompiledMeshes](const FMassExecutionContext& Context)
				{
					return CompiledMeshes.Contains(Context.GetConstSharedFragment<FMassStaticMeshFragment>().Mesh);
				});

			TArray<FMassEntityHandle> Entities;
			FMassExecutionContext Context(InEntityManager, /*InDeltaTimeSeconds*/0.f, /*bInFlushDeferredCommands*/false);
			Query.ForEachEntityChunk(Context, [&Entities](FMassExecutionContext& ChunkContext)
				{
					Entities.Append(ChunkContext.GetEntities());
				});
			if (!Entities.IsEmpty())
			{
				SignalSubsystem->SignalEntities(NavigationMeshCompiledSignalName, Entities);
			}
		};

	if (EntityManager->RequiresDeferredCommands())
	{
		EntityManager->Defer().PushCommand<FMassDeferredCommand<EMassCommandOperationType::None>>(MoveTemp(SignalEntities));
	}
	else
	{
		SignalEntities(*EntityManager);
	}
}
#endif // WITH_EDITOR
} // UE::NavigationRelevant

//----------------------------------------------------------------------//
// UMassNavigationElementProcessor
//----------------------------------------------------------------------//
UMassNavigationElementProcessor::UMassNavigationElementProcessor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, NewRelevantEntityQuery(*this)
{
	bRequiresGameThreadExecution = true;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllWorldModes);
	// The Apply stage of the Mass end-of-frame pass, so a paused or TimeOnly world registers its new entities too.
	// The navigation fragment queued here is added at the flush that ends the stage, so the signals raised at spawn find none.
	SetProcessingPhaseName(UE::MassEngine::EndOfFrameStageNames::Apply);
}

EProcessorExecutionFlags UMassNavigationElementProcessor::GetExecutionFlagsInternal(const TNotNull<const UObject*> Owner) const
{
	return UE::Mass::Navigation::PruneClientExecutionFlagIfNeeded(Owner, Super::GetExecutionFlagsInternal(Owner));
}

bool UMassNavigationElementProcessor::HasPendingWork(const FMassEntityManager& EntityManager)
{
	// The entities stay untagged while the world has no navigation system (see Execute), so the query match alone would keep the stage running.
	const UObject* EntityManagerOwner = EntityManager.GetOwner();
	const UWorld* World = EntityManagerOwner != nullptr ? EntityManagerOwner->GetWorld() : nullptr;
	return World != nullptr && World->GetNavigationSystem() != nullptr && Super::HasPendingWork(EntityManager);
}

void UMassNavigationElementProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	NewRelevantEntityQuery.AddConstSharedRequirement<FMassPhysicsCollisionSettingsFragment>();
	NewRelevantEntityQuery.AddConstSharedRequirement<FMassStaticMeshFragment>();
	NewRelevantEntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	// An ISM group entity carries its instances here.
	// A single mesh entity has none.
	NewRelevantEntityQuery.AddRequirement<FMassRenderISMFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	// Authored parameters survive the evaluation.
	// The defaults are only for entities without any.
	NewRelevantEntityQuery.AddConstSharedRequirement<FMassNavigationRelevantParameters>(EMassFragmentPresence::Optional);
	NewRelevantEntityQuery.AddTagRequirement<FMassNavigationEvaluatedTag>(EMassFragmentPresence::None);
	NewRelevantEntityQuery.AddRequirement<FMassNavigationRelevantFragment>(EMassFragmentAccess::None, EMassFragmentPresence::None);
}

void UMassNavigationElementProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	using namespace UE::NavigationRelevant;

	const UObject* EntityManagerOwner = ExecutionContext.GetEntityManagerChecked().GetOwner();
	check(EntityManagerOwner);

	UWorld* World = EntityManagerOwner->GetWorld();

	// The ExecutionFlags gate is decided when the stage is built, so re-check the precondition when the registrations below are queued.
	// Entities are left untagged, so they are retried once a navigation system exists.
	// The queued registrations run at the flush of this same stage and write to the navigation object repository, not to the navigation system.
	if (World == nullptr || World->GetNavigationSystem() == nullptr)
	{
		return;
	}

	const FConstSharedStruct ParametersSharedFragment = GetDefaultNavigationRelevantParameters(EntityManager);
	const double NowSeconds = World->GetTimeSeconds();

	NewRelevantEntityQuery.ForEachEntityChunk(ExecutionContext,
		[ParametersSharedFragment, NowSeconds](FMassExecutionContext& Context)
		{
			const FMassStaticMeshFragment& MeshFragment = Context.GetConstSharedFragment<FMassStaticMeshFragment>();
#if WITH_EDITOR
			// Left untagged, so the chunk is evaluated again once the mesh is compiled.
			if (const UStaticMesh* Mesh = MeshFragment.Mesh.Get(); Mesh && Mesh->IsCompiling())
			{
				return;
			}
#endif // WITH_EDITOR

			const TConstArrayView<FTransformFragment> TransformFragments = Context.GetFragmentView<FTransformFragment>();
			const TConstArrayView<FMassRenderISMFragment> GroupInstanceFragments = Context.GetFragmentView<FMassRenderISMFragment>();
			const FMassPhysicsCollisionSettingsFragment& CollisionSettingsFragment = Context.GetConstSharedFragment<FMassPhysicsCollisionSettingsFragment>();
			const bool bHasAuthoredParameters = Context.GetConstSharedFragmentPtr<FMassNavigationRelevantParameters>() != nullptr;

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				const FMassEntityHandle EntityHandle = Context.GetEntity(EntityIt);
				const FMassRenderISMFragment* GroupInstances = GroupInstanceFragments.IsEmpty() ? nullptr : &GroupInstanceFragments[EntityIt];

				// Both paths below add FMassNavigationEvaluatedTag so this entity is excluded from future runs.
				if (!IsNavigationRelevant(CollisionSettingsFragment, MeshFragment, TransformFragments[EntityIt], GroupInstances))
				{
					Context.Defer().AddTag<FMassNavigationEvaluatedTag>(EntityHandle);

					continue;
				}

				DeferNavigationRelevantFragmentAddition<FMassNavigationEvaluatedTag>(Context, EntityHandle, bHasAuthoredParameters, ParametersSharedFragment);
				DeferNavigationElementRegistration(Context, EntityHandle, NowSeconds);
			}
		});
}

//----------------------------------------------------------------------//
// UMassDirtyNavigationRelevantUpdateProcessor
//----------------------------------------------------------------------//
UMassDirtyNavigationRelevantUpdateProcessor::UMassDirtyNavigationRelevantUpdateProcessor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, EvaluatedEntityQuery(*this)
{
	bRequiresGameThreadExecution = true;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllWorldModes);
	// The Apply stage of the Mass end-of-frame pass, with the render-state consumers of the same signals.
	// A paused or TimeOnly world then drains the navigation signals too.
	// A game world delivers no settle signal while paused, so an element released for motion stays out until the world is unpaused.
	SetProcessingPhaseName(UE::MassEngine::EndOfFrameStageNames::Apply);
	// The signals raised when an entity spawns are consumed before UMassNavigationElementProcessor queues its navigation fragment.
	// Without the order, that holds only while the stage flushes its commands once, after both processors.
	ExecutionOrder.ExecuteBefore.Add(UMassNavigationElementProcessor::StaticClass()->GetFName());
}

EProcessorExecutionFlags UMassDirtyNavigationRelevantUpdateProcessor::GetExecutionFlagsInternal(const TNotNull<const UObject*> Owner) const
{
	return UE::Mass::Navigation::PruneClientExecutionFlagIfNeeded(Owner, Super::GetExecutionFlagsInternal(Owner));
}

void UMassDirtyNavigationRelevantUpdateProcessor::InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& EntityManager)
{
	Super::InitializeInternal(Owner, EntityManager);

	if (const UWorld* World = GetWorld())
	{
		if (UMassSignalSubsystem* SignalSubsystem = World->GetSubsystem<UMassSignalSubsystem>())
		{
			SubscribeToSignal(*SignalSubsystem, UE::Mass::Signals::TransformChanged);
			SubscribeToSignal(*SignalSubsystem, UE::Mass::Signals::MeshChanged);
			SubscribeToSignal(*SignalSubsystem, UE::Mass::Signals::CollisionSettingsChanged);

			// The throttle is decided once here, when the stage builds its processors, so the settle subscription and SignalEntities agree.
			// A later change of the cvar applies at the next stage build.
			bThrottleDirtyUpdates = UE::NavigationRelevant::ShouldThrottleNavigationDirtyUpdates(World);
			if (bThrottleDirtyUpdates)
			{
				SubscribeToSignal(*SignalSubsystem, UE::NavigationRelevant::NavigationSettleSignalName);
			}

#if WITH_EDITOR
			// A finished build changes no fragment, so the processor raises its own signal from the compilation event.
			SubscribeToSignal(*SignalSubsystem, UE::NavigationRelevant::NavigationMeshCompiledSignalName);
			AssetPostCompileHandle = FAssetCompilingManager::Get().OnAssetPostCompileEvent().AddWeakLambda(this,
				[WeakEntityManager = EntityManager.ToWeakPtr(), WeakSignalSubsystem = TWeakObjectPtr<UMassSignalSubsystem>(SignalSubsystem)]
				(const TArray<FAssetCompileData>& CompiledAssets)
				{
					UE::NavigationRelevant::SignalEntitiesOfCompiledMeshes(WeakEntityManager, WeakSignalSubsystem, CompiledAssets);
				});
#endif // WITH_EDITOR
		}
	}
}

#if WITH_EDITOR
void UMassDirtyNavigationRelevantUpdateProcessor::BeginDestroy()
{
	// Only initialized instances bind, so the class default object never reaches the compiling manager during shutdown.
	if (AssetPostCompileHandle.IsValid())
	{
		FAssetCompilingManager::Get().OnAssetPostCompileEvent().Remove(AssetPostCompileHandle);
		AssetPostCompileHandle.Reset();
	}

	Super::BeginDestroy();
}
#endif // WITH_EDITOR

void UMassDirtyNavigationRelevantUpdateProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddConstSharedRequirement<FMassPhysicsCollisionSettingsFragment>();
	EntityQuery.AddConstSharedRequirement<FMassStaticMeshFragment>();
	EntityQuery.AddConstSharedRequirement<FMassNavigationRelevantParameters>();
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassRenderISMFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	EntityQuery.AddRequirement<FMassNavigationRelevantFragment>(EMassFragmentAccess::ReadWrite);

	EvaluatedEntityQuery.AddConstSharedRequirement<FMassPhysicsCollisionSettingsFragment>();
	EvaluatedEntityQuery.AddConstSharedRequirement<FMassStaticMeshFragment>();
	EvaluatedEntityQuery.AddConstSharedRequirement<FMassNavigationRelevantParameters>(EMassFragmentPresence::Optional);
	EvaluatedEntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EvaluatedEntityQuery.AddRequirement<FMassRenderISMFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	EvaluatedEntityQuery.AddTagRequirement<FMassNavigationEvaluatedTag>(EMassFragmentPresence::All);
	EvaluatedEntityQuery.AddRequirement<FMassNavigationRelevantFragment>(EMassFragmentAccess::None, EMassFragmentPresence::None);
}

void UMassDirtyNavigationRelevantUpdateProcessor::SignalEntities(
	FMassEntityManager& EntityManager,
	FMassExecutionContext& ExecutionContext,
	FMassSignalNameLookup& EntitySignals)
{
	using namespace UE::NavigationRelevant;

	const UObject* EntityManagerOwner = ExecutionContext.GetEntityManagerChecked().GetOwner();
	check(EntityManagerOwner);

	UWorld* World = GetWorld();

	// The ExecutionFlags gate is decided when the stage is built, so re-check the precondition the element updates below depend on.
	if (World == nullptr || World->GetNavigationSystem() == nullptr)
	{
		return;
	}

	const double NowSeconds = World->GetTimeSeconds();

	// A settings change may make an evaluated non-relevant entity relevant; registering it here keeps the tag in place,
	// so the common case of an entity staying non-relevant costs no archetype move.
	const FConstSharedStruct ParametersSharedFragment = GetDefaultNavigationRelevantParameters(EntityManager);
	TArray<FName> EvaluatedEntitySignals;
	EvaluatedEntityQuery.ForEachEntityChunk(ExecutionContext,
		[ParametersSharedFragment, NowSeconds, &EntitySignals, &EvaluatedEntitySignals](FMassExecutionContext& Context)
		{
			const TConstArrayView<FTransformFragment> TransformFragments = Context.GetFragmentView<FTransformFragment>();
			const TConstArrayView<FMassRenderISMFragment> GroupInstanceFragments = Context.GetFragmentView<FMassRenderISMFragment>();
			const FMassStaticMeshFragment& MeshFragment = Context.GetConstSharedFragment<FMassStaticMeshFragment>();
			const FMassPhysicsCollisionSettingsFragment& CollisionSettingsFragment = Context.GetConstSharedFragment<FMassPhysicsCollisionSettingsFragment>();
			const bool bHasAuthoredParameters = Context.GetConstSharedFragmentPtr<FMassNavigationRelevantParameters>() != nullptr;

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				const FMassEntityHandle Entity = Context.GetEntity(EntityIt);
				const FMassRenderISMFragment* GroupInstances = GroupInstanceFragments.IsEmpty() ? nullptr : &GroupInstanceFragments[EntityIt];
				EvaluatedEntitySignals.Reset();
				EntitySignals.GetSignalsForEntity(Entity, EvaluatedEntitySignals);
				if (!HasSettingsChangedSignal(EvaluatedEntitySignals)
					|| !IsNavigationRelevant(CollisionSettingsFragment, MeshFragment, TransformFragments[EntityIt], GroupInstances))
				{
					continue;
				}

				DeferNavigationRelevantFragmentAddition<>(Context, Entity, bHasAuthoredParameters, ParametersSharedFragment);
				DeferNavigationElementRegistration(Context, Entity, NowSeconds);
			}
		});

	// Without the throttle, every transform, mesh or collision settings change registers or updates the element, or releases it once irrelevant.
	// A world that is not a game world takes this path too, so an entity moved in the editor is never held out for motion.
	if (!bThrottleDirtyUpdates)
	{
		EntityQuery.ForEachEntityChunk(ExecutionContext,
			[&EntityManager, World, NowSeconds](FMassExecutionContext& Context)
			{
				const TConstArrayView<FTransformFragment> TransformFragments = Context.GetFragmentView<FTransformFragment>();
				const TConstArrayView<FMassRenderISMFragment> GroupInstanceFragments = Context.GetFragmentView<FMassRenderISMFragment>();
				const TArrayView<FMassNavigationRelevantFragment> NavigationRelevantFragments = Context.GetMutableFragmentView<FMassNavigationRelevantFragment>();

				const FMassPhysicsCollisionSettingsFragment& CollisionSettingsFragment = Context.GetConstSharedFragment<FMassPhysicsCollisionSettingsFragment>();
				const FMassStaticMeshFragment& MeshFragment = Context.GetConstSharedFragment<FMassStaticMeshFragment>();
				const FMassNavigationRelevantParameters& NavigationRelevantParameters = Context.GetConstSharedFragment<FMassNavigationRelevantParameters>();

				for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
				{
					const FMassRenderISMFragment* GroupInstances = GroupInstanceFragments.IsEmpty() ? nullptr : &GroupInstanceFragments[EntityIt];
					if (IsNavigationRelevant(CollisionSettingsFragment, MeshFragment, TransformFragments[EntityIt], GroupInstances))
					{
						RegisterNavigationElement(EntityManager, World, Context.GetEntity(EntityIt), MeshFragment, TransformFragments[EntityIt]
							, NavigationRelevantParameters, GroupInstances, NowSeconds, NavigationRelevantFragments[EntityIt]);
					}
					else
					{
						NavigationRelevantFragments[EntityIt].Release(World);
					}
				}
			});

		return;
	}

	UMassSignalSubsystem* SignalSubsystem = World->GetSubsystem<UMassSignalSubsystem>();

	// SignalEntities only runs because the signal subsystem delivered a signal to this world, so it is normally
	// valid; bail out rather than run the speed/settle math without it if that ever does not hold.
	if (!SignalSubsystem)
	{
		return;
	}

	TArray<FName> SignalsForEntity;
	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[&EntityManager, EntityManagerOwner, World, SignalSubsystem, NowSeconds, &EntitySignals, &SignalsForEntity](FMassExecutionContext& Context)
		{
			const TConstArrayView<FTransformFragment> TransformFragments = Context.GetFragmentView<FTransformFragment>();
			const TConstArrayView<FMassRenderISMFragment> GroupInstanceFragments = Context.GetFragmentView<FMassRenderISMFragment>();
			const TArrayView<FMassNavigationRelevantFragment> NavigationRelevantFragments = Context.GetMutableFragmentView<FMassNavigationRelevantFragment>();

			const FMassPhysicsCollisionSettingsFragment& CollisionSettingsFragment = Context.GetConstSharedFragment<FMassPhysicsCollisionSettingsFragment>();
			const FMassStaticMeshFragment& MeshFragment = Context.GetConstSharedFragment<FMassStaticMeshFragment>();
			const FMassNavigationRelevantParameters& NavigationRelevantParameters = Context.GetConstSharedFragment<FMassNavigationRelevantParameters>();

			// Add the element if it is not registered yet, otherwise update it in place. Refreshes LastDirtiedTransform.
			auto DirtyNavigationElement =
				[&EntityManager, EntityManagerOwner, World, &Context, &NavigationRelevantFragments,
				&TransformFragments, &GroupInstanceFragments, &MeshFragment, &NavigationRelevantParameters]
				(const FMassExecutionContext::FEntityIterator& EntityIt)
			{
				FMassNavigationRelevantFragment& NavFragment = NavigationRelevantFragments[EntityIt];
				FNavigationElement Element(*EntityManagerOwner, Context.GetEntity(EntityIt).AsNumber());
				ConfigureNavigationElement(EntityManager, MeshFragment, TransformFragments[EntityIt], NavigationRelevantParameters
					, GroupInstanceFragments.IsEmpty() ? nullptr : &GroupInstanceFragments[EntityIt], Element);
				NavFragment.RegisterOrUpdate(World, MoveTemp(Element));
				NavFragment.LastDirtiedTransform = TransformFragments[EntityIt].GetTransform();
				NavFragment.bHeldOutForMotion = false;
			};

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				FMassNavigationRelevantFragment& NavFragment = NavigationRelevantFragments[EntityIt];
				const FTransform& CurrentTransform = TransformFragments[EntityIt].GetTransform();
				const FMassRenderISMFragment* GroupInstances = GroupInstanceFragments.IsEmpty() ? nullptr : &GroupInstanceFragments[EntityIt];
				const bool bWasRegistered = NavFragment.IsRegistered();

				SignalsForEntity.Reset();
				EntitySignals.GetSignalsForEntity(Context.GetEntity(EntityIt), SignalsForEntity);
				const bool bSettingsChanged = HasSettingsChangedSignal(SignalsForEntity);
				const bool bTransformChanged = SignalsForEntity.Contains(UE::Mass::Signals::TransformChanged);
				const bool bSettleCheck = SignalsForEntity.Contains(NavigationSettleSignalName);

				// A settle signal that fires is no longer in flight: clear the flag now, before any early-out, so it stays
				// accurate across relevance changes and we never leave the flag set with no signal queued (or vice versa).
				if (bSettleCheck)
				{
					NavFragment.bSettleCheckScheduled = false;
				}

				// No longer navigation-relevant (e.g. collision disabled or zero scale): make sure it is unregistered.
				if (!IsNavigationRelevant(CollisionSettingsFragment, MeshFragment, TransformFragments[EntityIt], GroupInstances))
				{
					NavFragment.Release(World);
					NavFragment.bHeldOutForMotion = false;

					// Keep the settle alive if it fired here: the entity may regain relevance with no further signal to
					// wake us, so retry until it is relevant again (and re-added) or destroyed.
					if (bSettleCheck)
					{
						SignalSubsystem->DelaySignalEntityDeferred(Context, NavigationSettleSignalName, Context.GetEntity(EntityIt), NavigationSettleDelaySeconds);
						NavFragment.bSettleCheckScheduled = true;
					}

					continue;
				}

				// A move below the jitter floor is treated as rest: we neither read it as speed nor advance the sample, so
				// rest jitter cannot be mistaken for motion nor keep the settle clock from advancing.
				bool bMovingFast = false;
				if (bTransformChanged)
				{
					const double DeltaTimeSeconds = NowSeconds - NavFragment.LastSampledTimeSeconds;
					const float MoveDistance = static_cast<float>((CurrentTransform.GetLocation() - NavFragment.LastSampledLocation).Size());
					if (MoveDistance >= NavigationJitterDistanceThreshold)
					{
						// A gap longer than the settle delay means the entity was at rest, so the elapsed time spans the idle
						// period rather than the move. Re-base the sample and read the real speed on the next move instead.
						if (DeltaTimeSeconds > UE_KINDA_SMALL_NUMBER && DeltaTimeSeconds <= NavigationSettleDelaySeconds)
						{
							const float SpeedCmPerSecond = static_cast<float>(MoveDistance / DeltaTimeSeconds);
							bMovingFast = SpeedCmPerSecond >= NavigationMovingSpeedThreshold;
						}
						NavFragment.LastSampledLocation = CurrentTransform.GetLocation();
						NavFragment.LastSampledTimeSeconds = NowSeconds;
					}
				}

				// Consume a settle-check signal: it is settled if no move happened for the delay, otherwise wait the rest.
				bool bSettledLongEnough = false;
				if (bSettleCheck)
				{
					const double IdleSeconds = NowSeconds - NavFragment.LastSampledTimeSeconds;
					if (IdleSeconds + UE_KINDA_SMALL_NUMBER >= NavigationSettleDelaySeconds)
					{
						bSettledLongEnough = true;
					}
					else
					{
						SignalSubsystem->DelaySignalEntityDeferred(Context, NavigationSettleSignalName, Context.GetEntity(EntityIt), static_cast<float>(NavigationSettleDelaySeconds - IdleSeconds));
						NavFragment.bSettleCheckScheduled = true;
					}
				}

				// Arm a settle check after a move so we re-evaluate once the entity stops. bSettleCheckScheduled keeps exactly
				// one delayed signal in flight per entity; it is cleared above when that signal fires.
				if (bTransformChanged && !NavFragment.bSettleCheckScheduled)
				{
					SignalSubsystem->DelaySignalEntityDeferred(Context, NavigationSettleSignalName, Context.GetEntity(EntityIt), NavigationSettleDelaySeconds);
					NavFragment.bSettleCheckScheduled = true;
				}

				// While moving fast, keep the entity out of the navmesh; the armed settle check re-adds it once it stops.
				if (bMovingFast)
				{
					NavFragment.Release(World);
					NavFragment.bHeldOutForMotion = true;
					continue;
				}

				// An entity held out of the navmesh for motion stays out until its settle check runs: a settings-only batch
				// carries no sample to read a speed from, so it must not re-add the element the throttle removed.
				if (!bTransformChanged && !bSettleCheck && NavFragment.bHeldOutForMotion)
				{
					continue;
				}

				// Dirty on a mesh or settings change, a slow move that crossed the footprint threshold, or once the entity has settled.
				bool bShouldDirty = bSettingsChanged
					|| (bTransformChanged && HasMovedEnoughToDirtyNavigation(CurrentTransform, NavFragment.LastDirtiedTransform));
				if (!bShouldDirty && bSettledLongEnough)
				{
					// A settled group registers any pose past the rest floor, as a small move at its pivot can carry far instances a long way.
					// @todo The settle clock follows the pivot, so a group turning in place reads as settled and registers every settle delay.
					bShouldDirty = !NavFragment.IsRegistered()
						|| (GroupInstances != nullptr
							? HasMovedPastRestFloor(CurrentTransform, NavFragment.LastDirtiedTransform)
							: HasMovedEnoughToDirtyNavigation(CurrentTransform, NavFragment.LastDirtiedTransform));
				}

				if (bShouldDirty)
				{
					DirtyNavigationElement(EntityIt);
				}
			}
		});
}

//----------------------------------------------------------------------//
// UMassNavigationElementReleaser
//----------------------------------------------------------------------//
UMassNavigationElementReleaser::UMassNavigationElementReleaser()
	: EntityQuery(*this)
{
	// Observers are gated once in FMassObserverManager::Initialize while the producers are gated whenever their stage is built,
	// so a client gate here could outlive the producers' pruning; an element registered by a producer must always be released.
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllWorldModes);
	ObservedTypes.Add(FMassNavigationRelevantFragment::StaticStruct());
	ObservedOperations = EMassObservedOperationFlags::Remove;
	bRequiresGameThreadExecution = true;
}

void UMassNavigationElementReleaser::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassNavigationRelevantFragment>(EMassFragmentAccess::ReadWrite);
}

void UMassNavigationElementReleaser::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[World = GetWorld()](FMassExecutionContext& Context)
		{
			const TArrayView<FMassNavigationRelevantFragment> NavigationRelevantFragments = Context.GetMutableFragmentView<FMassNavigationRelevantFragment>();
			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				NavigationRelevantFragments[EntityIt].Release(World);
			}
		});
}

//----------------------------------------------------------------------//
// UMassNavigationRelevanceLostObserver
//----------------------------------------------------------------------//
UMassNavigationRelevanceLostObserver::UMassNavigationRelevanceLostObserver()
	: EntityQuery(*this)
{
	// Same gating constraint as UMassNavigationElementReleaser: never narrowed on clients.
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllWorldModes);
	// The parameters are captured at registration, so a swap, reported as a removal and an add, also returns the entity to evaluation.
	ObservedTypes.Append({
		FMassPhysicsCollisionSettingsFragment::StaticStruct(),
		FMassStaticMeshFragment::StaticStruct(),
		FMassNavigationRelevantParameters::StaticStruct(),
		FTransformFragment::StaticStruct()});
	ObservedOperations = EMassObservedOperationFlags::RemoveElement;
}

void UMassNavigationRelevanceLostObserver::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	// Evaluated entities with or without a navigation fragment; RemoveElements skips the elements an entity does not have.
	EntityQuery.AddTagRequirement<FMassNavigationEvaluatedTag>(EMassFragmentPresence::All);
	EntityQuery.AddRequirement<FMassNavigationRelevantFragment>(EMassFragmentAccess::None, EMassFragmentPresence::Optional);
}

void UMassNavigationRelevanceLostObserver::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[](FMassExecutionContext& Context)
		{
			// The parameters stay: an entity that authored them keeps them for the next evaluation, and the defaults are value-deduplicated.
			Context.Defer().RemoveElements<FMassNavigationRelevantFragment, FMassNavigationEvaluatedTag>(Context.GetEntities());
		});
}
