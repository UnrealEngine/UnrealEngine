// Copyright Epic Games, Inc. All Rights Reserved.

#include "AI/MassEngineNavigationProcessors.h"

#include "AI/MassEngineNavigationUtils.h"
#include "Engine/StaticMesh.h"
#include "Mass/Commands.h"
#include "Mass/EntityFragments.h"
#include "MassEngineTypes.h"
#include "Mass/ExecutionContext.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Physics/MassEnginePhysicsFragments.h"
#include "MassSignalSubsystem.h"

#include "AI/NavigationSystemBase.h"
#include "AI/Navigation/NavCollisionBase.h"
#include "AI/Navigation/NavigationElement.h"
#include "AI/Navigation/NavigationRelevantData.h"
#include "HAL/IConsoleManager.h"

// Helper

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassEngineNavigationProcessors)

namespace UE::NavigationRelevant
{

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
static float NavigationJitterDistanceThreshold = 1.f; // cm
static FAutoConsoleVariableRef CVarNavigationJitterDistanceThreshold(
	TEXT("mass.navigation.JitterDistanceThreshold"),
	NavigationJitterDistanceThreshold,
	TEXT("Minimum per-sample displacement (cm) for a move to count as motion, filtering rest jitter."));

// Time without a qualifying move after which a settled entity is (re)added to the navmesh.
static float NavigationSettleDelaySeconds = 2.f;
static FAutoConsoleVariableRef CVarNavigationSettleDelaySeconds(
	TEXT("mass.navigation.SettleDelaySeconds"),
	NavigationSettleDelaySeconds,
	TEXT("Time (s) without a qualifying move after which a settled entity is re-added to the navmesh."));

// Internal signal this processor schedules on itself to re-evaluate an entity once it has stopped moving.
const FName NavigationSettleSignalName(TEXT("NavigationSettleCheck"));

// Returns true if the entity moved far enough from the last dirtied transform to warrant a navigation update.
static bool HasMovedEnoughToDirtyNavigation(const FTransform& NewTransform, const FTransform& LastDirtiedTransform)
{
	if ((NewTransform.GetLocation() - LastDirtiedTransform.GetLocation()).SizeSquared() >= FMath::Square(NavigationDirtyDistanceThreshold))
	{
		return true;
	}

	const double DeltaRotationDeg = FMath::RadiansToDegrees(NewTransform.GetRotation().AngularDistance(LastDirtiedTransform.GetRotation()));
	if (DeltaRotationDeg >= NavigationDirtyRotationThresholdDeg)
	{
		return true;
	}

	return !NewTransform.GetScale3D().Equals(LastDirtiedTransform.GetScale3D(), NavigationDirtyScaleThreshold);
}

static bool IsNavigationRelevant(const FMassPhysicsCollisionSettingsFragment& CollisionSettingsFragment,
								const FMassStaticMeshFragment& MeshFragment,
								const FTransformFragment& TransformFragment)
{
	if (TransformFragment.GetTransform().GetScale3D().IsNearlyZero())
	{
		return false;
	}

	// @see UPrimitiveComponent::IsNavigationRelevant()
	{
		// Primary gate, explicit per-entity opt-out that short-circuits before the collision-derived checks below.
		if (!CollisionSettingsFragment.bCanAffectNavigation)
		{
			return false;
		}

		if (!CollisionEnabledHasQuery(CollisionSettingsFragment.CollisionType))
		{
			return false;
		}

		const FCollisionResponseContainer& ResponseToChannels = CollisionSettingsFragment.CollisionResponse;
		if (!(ResponseToChannels.GetResponse(ECC_Pawn) == ECR_Block
			|| ResponseToChannels.GetResponse(ECC_Vehicle) == ECR_Block))
		{
			return false;
		}
	}

	// @see UStaticMeshComponent::IsNavigationRelevant()
	const UStaticMesh* Mesh = MeshFragment.Mesh.Get();
	return Mesh != nullptr && !Mesh->IsCompiling() && Mesh->IsNavigationRelevant();
}

static void GetNavigationData(const FNavigationElement& Element, const FMassNavigationRelevantParameters& Parameters, const TWeakObjectPtr<UNavCollisionBase> WeakNavCollision, FNavigationRelevantData& OutData)
{
	// @see UPrimitiveComponent::GetNavigationData
	if (Parameters.bFillCollisionUnderneathForNavData)
	{
		FCompositeNavModifier CompositeNavModifier;
		CompositeNavModifier.SetFillCollisionUnderneathForNavmesh(true);
		OutData.Modifiers.Add(CompositeNavModifier);
	}

	// @see UStaticMeshComponent::GetNavigationData
	// but here we don't expose options to override the export (i.e., bOverrideNavigationExport & bForceNavigationObstacle)
	if (UNavCollisionBase* NavCollision = WeakNavCollision.Get())
	{
		if (NavCollision->IsDynamicObstacle())
		{
			NavCollision->GetNavigationModifier(OutData.Modifiers, Element.GetTransform());
		}

		// @todo: allow nav collision to use specific area class
		//if (NavArea)
		//{
		//	NavCollision->GetNavigationModifier(Data.Modifiers, Transform);
		//	TArray<FAreaNavModifier> Areas = Data.Modifiers.GetMutableAreas();
		//	for (FAreaNavModifier& Area : Areas)
		//	{
		//		Area.SetAreaClass(NavArea);
		//	}
		//}
	}
}

static bool DoCustomNavigableGeometryExport(const FNavigationElement& Element, const TWeakObjectPtr<UNavCollisionBase> WeakNavCollision, FNavigableGeometryExport& OutGeomExport)
{
	if (const UNavCollisionBase* NavCollision = WeakNavCollision.Get())
	{
		// Dynamic obstacles are handled from GetNavigationData using NavModifiers
		if (NavCollision->IsDynamicObstacle())
		{
			// returning 'false' to skip call to the default export (i.e. ExportRigidBodySetup) since we only use the
			// geometry to mark an obstacle.
			return false;
		}

		if (const bool bHasExportedGeometry = NavCollision->ExportGeometry(Element.GetTransform(), OutGeomExport))
		{
			// returning 'false' to skip call to the default export (i.e. ExportRigidBodySetup) since the export
			// was handled by the NavCollision.
			return false;
		}
	}

	return true;
}

static void ConfigureElement(
	const UObject* Owner,
	FNavigationElement& OutElement,
	const FMassStaticMeshFragment& MeshFragment,
	const FTransformFragment& TransformFragment,
	const FMassNavigationRelevantParameters& NavigationRelevantParameters)
{
	const UStaticMesh* StaticMesh = MeshFragment.Mesh.Get();
	const FTransform& Transform = TransformFragment.GetTransform();
	if (StaticMesh)
	{
		OutElement.SetBodySetup(StaticMesh->GetBodySetup());
		OutElement.SetBounds(StaticMesh->GetNavigationBounds(Transform));
	}
	OutElement.SetTransform(Transform);

	// The generator runs CustomGeometryExportDelegate only on an element declaring custom geometry,
	// as every static mesh component does.
	OutElement.SetGeometryExportType(EHasCustomNavigableGeometry::Yes);

	OutElement.NavigationDataExportDelegate.BindWeakLambda(Owner,
		[NavigationRelevantParameters, WeakNavCollision = TWeakObjectPtr<UNavCollisionBase>(StaticMesh ? StaticMesh->GetNavCollision() : nullptr)]
		(const FNavigationElement& Element, FNavigationRelevantData& OutNavigationRelevantData)
		{
			GetNavigationData(
				Element,
				NavigationRelevantParameters,
				WeakNavCollision,
				OutNavigationRelevantData);
		});
	OutElement.CustomGeometryExportDelegate.BindWeakLambda(Owner,
		[WeakNavCollision = TWeakObjectPtr<UNavCollisionBase>(StaticMesh ? StaticMesh->GetNavCollision() : nullptr)]
		(const FNavigationElement& Element, FNavigableGeometryExport& OutGeometry, bool& bOutExportDefaultGeometry)
		{
			bOutExportDefaultGeometry = DoCustomNavigableGeometryExport(
				Element,
				WeakNavCollision,
				OutGeometry);
		});
}

static FConstSharedStruct GetDefaultNavigationRelevantParameters(FMassEntityManager& EntityManager)
{
	// @todo: hardcoded for now but should use some default settings and eventually add dedicated component to override settings
	FMassNavigationRelevantParameters Parameters;
	Parameters.bFillCollisionUnderneathForNavData = false;
	return EntityManager.GetOrCreateConstSharedFragment(Parameters);
}

// Registers or updates the element of a relevant entity in place and seeds the throttle baseline when the throttle is enabled.
static void RegisterNavigationElement(
	const UObject* EntityManagerOwner,
	UWorld* World,
	const FMassEntityHandle EntityHandle,
	const FMassStaticMeshFragment& MeshFragment,
	const FTransformFragment& TransformFragment,
	const FMassNavigationRelevantParameters& Parameters,
	const double NowSeconds,
	FMassNavigationRelevantFragment& InOutNavigationRelevantFragment)
{
	FNavigationElement Element(*EntityManagerOwner, EntityHandle.AsNumber());
	ConfigureElement(EntityManagerOwner, Element, MeshFragment, TransformFragment, Parameters);

	// @todo The registration fails while the navigation system is static (UNavigationSystemV1::IsNavigationSystemStatic),
	//       yet the entity is tagged as evaluated and never retried.
	InOutNavigationRelevantFragment.RegisterOrUpdate(World, MoveTemp(Element));

	if (bThrottleNavigationDirtyUpdates)
	{
		const FTransform& EntityTransform = TransformFragment.GetTransform();
		InOutNavigationRelevantFragment.LastDirtiedTransform = EntityTransform;
		InOutNavigationRelevantFragment.LastSampledLocation = EntityTransform.GetLocation();
		InOutNavigationRelevantFragment.LastSampledTimeSeconds = NowSeconds;
	}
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

			FMassNavigationRelevantFragment* NavigationRelevantFragment
				= EntityManager.GetFragmentDataPtr<FMassNavigationRelevantFragment>(EntityHandle);
			const FTransformFragment* TransformFragment = EntityManager.GetFragmentDataPtr<FTransformFragment>(EntityHandle);
			const FMassStaticMeshFragment* MeshFragment = EntityManager.GetConstSharedFragmentDataPtr<FMassStaticMeshFragment>(EntityHandle);
			const FMassNavigationRelevantParameters* Parameters
				= EntityManager.GetConstSharedFragmentDataPtr<FMassNavigationRelevantParameters>(EntityHandle);

			// Null for a stale handle as well as for an element the entity no longer carries.
			if (NavigationRelevantFragment == nullptr
				|| TransformFragment == nullptr
				|| MeshFragment == nullptr
				|| Parameters == nullptr)
			{
				return;
			}

			RegisterNavigationElement(EntityManagerOwner, World, EntityHandle, *MeshFragment, *TransformFragment, *Parameters, NowSeconds
				, *NavigationRelevantFragment);
		};

	Context.Defer().PushCommand<FMassDeferredCommand<EMassCommandOperationType::None>>(MoveTemp(RegisterElement));
}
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
}

EProcessorExecutionFlags UMassNavigationElementProcessor::GetExecutionFlagsInternal(const TNotNull<const UObject*> Owner) const
{
	return UE::Mass::Navigation::PruneClientExecutionFlagIfNeeded(Owner, Super::GetExecutionFlagsInternal(Owner));
}

void UMassNavigationElementProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	NewRelevantEntityQuery.AddConstSharedRequirement<FMassPhysicsCollisionSettingsFragment>();
	NewRelevantEntityQuery.AddConstSharedRequirement<FMassStaticMeshFragment>();
	NewRelevantEntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	NewRelevantEntityQuery.AddTagRequirement<FMassNavigationEvaluatedTag>(EMassFragmentPresence::None);
	NewRelevantEntityQuery.AddRequirement<FMassNavigationRelevantFragment>(EMassFragmentAccess::None, EMassFragmentPresence::None);
}

void UMassNavigationElementProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	using namespace UE::NavigationRelevant;

	const UObject* EntityManagerOwner = ExecutionContext.GetEntityManagerChecked().GetOwner();
	check(EntityManagerOwner);

	UWorld* World = EntityManagerOwner->GetWorld();

	// The ExecutionFlags gate is decided at graph build, so re-check the precondition when the registrations below are queued.
	// Entities are left untagged, so they are retried once a navigation system exists.
	// The queued registrations run at the flush of this same tick and write to the navigation object repository, not to the navigation system.
	if (World == nullptr || World->GetNavigationSystem() == nullptr)
	{
		return;
	}

	const FConstSharedStruct ParametersSharedFragment = GetDefaultNavigationRelevantParameters(EntityManager);
	const double NowSeconds = World->GetTimeSeconds();

	NewRelevantEntityQuery.ForEachEntityChunk(ExecutionContext,
		[ParametersSharedFragment, NowSeconds](FMassExecutionContext& Context)
		{
			const TConstArrayView<FTransformFragment> TransformFragments = Context.GetFragmentView<FTransformFragment>();
			const FMassStaticMeshFragment& MeshFragment = Context.GetConstSharedFragment<FMassStaticMeshFragment>();
			const FMassPhysicsCollisionSettingsFragment& CollisionSettingsFragment = Context.GetConstSharedFragment<FMassPhysicsCollisionSettingsFragment>();

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				const FMassEntityHandle EntityHandle = Context.GetEntity(EntityIt);

				// Both paths below add FMassNavigationEvaluatedTag so this entity is excluded from future runs.
				if (!IsNavigationRelevant(CollisionSettingsFragment, MeshFragment, TransformFragments[EntityIt]))
				{
					Context.Defer().AddTag<FMassNavigationEvaluatedTag>(EntityHandle);

					continue;
				}

				FMassArchetypeSharedFragmentValues SharedValues;
				SharedValues.Add(ParametersSharedFragment);
				// No fragment payload: the archetype move default-initializes the fragment the registration below fills in.
				Context.Defer().AddElementsWithSharedFragments<FMassNavigationRelevantFragment, FMassNavigationEvaluatedTag>(EntityHandle
					, MoveTemp(SharedValues));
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

			// Only subscribe to the internal settle signal when the throttle is enabled. The cvar is read once here at
			// init, so it acts as a startup switch: the off path never schedules the settle signal and never needs it.
			if (UE::NavigationRelevant::bThrottleNavigationDirtyUpdates)
			{
				SubscribeToSignal(*SignalSubsystem, UE::NavigationRelevant::NavigationSettleSignalName);
			}
		}
	}
}

void UMassDirtyNavigationRelevantUpdateProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddConstSharedRequirement<FMassPhysicsCollisionSettingsFragment>();
	EntityQuery.AddConstSharedRequirement<FMassStaticMeshFragment>();
	EntityQuery.AddConstSharedRequirement<FMassNavigationRelevantParameters>();
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassNavigationRelevantFragment>(EMassFragmentAccess::ReadWrite);

	EvaluatedEntityQuery.AddConstSharedRequirement<FMassPhysicsCollisionSettingsFragment>();
	EvaluatedEntityQuery.AddConstSharedRequirement<FMassStaticMeshFragment>();
	EvaluatedEntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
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

	// The ExecutionFlags gate is decided at graph build, so re-check the precondition the element updates below depend on.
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
			const FMassStaticMeshFragment& MeshFragment = Context.GetConstSharedFragment<FMassStaticMeshFragment>();
			const FMassPhysicsCollisionSettingsFragment& CollisionSettingsFragment = Context.GetConstSharedFragment<FMassPhysicsCollisionSettingsFragment>();

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				const FMassEntityHandle Entity = Context.GetEntity(EntityIt);
				EvaluatedEntitySignals.Reset();
				EntitySignals.GetSignalsForEntity(Entity, EvaluatedEntitySignals);
				const bool bSettingsChanged = EvaluatedEntitySignals.Contains(UE::Mass::Signals::CollisionSettingsChanged)
					|| EvaluatedEntitySignals.Contains(UE::Mass::Signals::MeshChanged);
				if (!bSettingsChanged || !IsNavigationRelevant(CollisionSettingsFragment, MeshFragment, TransformFragments[EntityIt]))
				{
					continue;
				}

				FMassArchetypeSharedFragmentValues SharedValues;
				SharedValues.Add(ParametersSharedFragment);
				Context.Defer().AddElementsWithSharedFragments<FMassNavigationRelevantFragment>(Entity, MoveTemp(SharedValues));
				DeferNavigationElementRegistration(Context, Entity, NowSeconds);
			}
		});

	// When the throttle is disabled, fall back to the exact pre-throttle behavior: re-dirty navigation on every
	// transform or mesh change. Kept as a standalone path so the diff shows plainly what runs when the throttle is off.
	if (!bThrottleNavigationDirtyUpdates)
	{
		EntityQuery.ForEachEntityChunk(ExecutionContext,
			[EntityManagerOwner, World](FMassExecutionContext& Context)
			{
				const TConstArrayView<FTransformFragment> TransformFragments = Context.GetFragmentView<FTransformFragment>();
				const TArrayView<FMassNavigationRelevantFragment> NavigationRelevantFragments = Context.GetMutableFragmentView<FMassNavigationRelevantFragment>();

				const FMassPhysicsCollisionSettingsFragment& CollisionSettingsFragment = Context.GetConstSharedFragment<FMassPhysicsCollisionSettingsFragment>();
				const FMassStaticMeshFragment& MeshFragment = Context.GetConstSharedFragment<FMassStaticMeshFragment>();
				const FMassNavigationRelevantParameters& NavigationRelevantParameters = Context.GetConstSharedFragment<FMassNavigationRelevantParameters>();

				for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
				{
					if (IsNavigationRelevant(CollisionSettingsFragment, MeshFragment, TransformFragments[EntityIt]))
					{
						FNavigationElement Element(*EntityManagerOwner, Context.GetEntity(EntityIt).AsNumber());
						ConfigureElement(EntityManagerOwner, Element, MeshFragment, TransformFragments[EntityIt], NavigationRelevantParameters);
						NavigationRelevantFragments[EntityIt].RegisterOrUpdate(World, MoveTemp(Element));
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
		[EntityManagerOwner, World, SignalSubsystem, NowSeconds, &EntitySignals, &SignalsForEntity](FMassExecutionContext& Context)
		{
			const TConstArrayView<FTransformFragment> TransformFragments = Context.GetFragmentView<FTransformFragment>();
			const TArrayView<FMassNavigationRelevantFragment> NavigationRelevantFragments = Context.GetMutableFragmentView<FMassNavigationRelevantFragment>();

			const FMassPhysicsCollisionSettingsFragment& CollisionSettingsFragment = Context.GetConstSharedFragment<FMassPhysicsCollisionSettingsFragment>();
			const FMassStaticMeshFragment& MeshFragment = Context.GetConstSharedFragment<FMassStaticMeshFragment>();
			const FMassNavigationRelevantParameters& NavigationRelevantParameters = Context.GetConstSharedFragment<FMassNavigationRelevantParameters>();

			// Add the element if it is not registered yet, otherwise update it in place. Refreshes LastDirtiedTransform.
			auto DirtyNavigationElement =
				[EntityManagerOwner, World, &Context, &NavigationRelevantFragments,
				&TransformFragments, &MeshFragment, &NavigationRelevantParameters]
				(const FMassExecutionContext::FEntityIterator& EntityIt)
			{
				FMassNavigationRelevantFragment& NavFragment = NavigationRelevantFragments[EntityIt];
				FNavigationElement Element(*EntityManagerOwner, Context.GetEntity(EntityIt).AsNumber());
				ConfigureElement(EntityManagerOwner, Element, MeshFragment, TransformFragments[EntityIt], NavigationRelevantParameters);
				NavFragment.RegisterOrUpdate(World, MoveTemp(Element));
				NavFragment.LastDirtiedTransform = TransformFragments[EntityIt].GetTransform();
				NavFragment.bHeldOutForMotion = false;
			};

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				FMassNavigationRelevantFragment& NavFragment = NavigationRelevantFragments[EntityIt];
				const FTransform& CurrentTransform = TransformFragments[EntityIt].GetTransform();
				const bool bWasRegistered = NavFragment.IsRegistered();

				SignalsForEntity.Reset();
				EntitySignals.GetSignalsForEntity(Context.GetEntity(EntityIt), SignalsForEntity);
				const bool bSettingsChanged = SignalsForEntity.Contains(UE::Mass::Signals::MeshChanged)
					|| SignalsForEntity.Contains(UE::Mass::Signals::CollisionSettingsChanged);
				const bool bTransformChanged = SignalsForEntity.Contains(UE::Mass::Signals::TransformChanged);
				const bool bSettleCheck = SignalsForEntity.Contains(NavigationSettleSignalName);

				// A settle signal that fires is no longer in flight: clear the flag now, before any early-out, so it stays
				// accurate across relevance changes and we never leave the flag set with no signal queued (or vice versa).
				if (bSettleCheck)
				{
					NavFragment.bSettleCheckScheduled = false;
				}

				// No longer navigation-relevant (e.g. collision disabled or zero scale): make sure it is unregistered.
				if (!IsNavigationRelevant(CollisionSettingsFragment, MeshFragment, TransformFragments[EntityIt]))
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
				const bool bShouldDirty = bSettingsChanged
					|| (bTransformChanged && HasMovedEnoughToDirtyNavigation(CurrentTransform, NavFragment.LastDirtiedTransform))
					|| (bSettledLongEnough && (!NavFragment.IsRegistered() || HasMovedEnoughToDirtyNavigation(CurrentTransform, NavFragment.LastDirtiedTransform)));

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
	// Observers are gated once in FMassObserverManager::Initialize while phase processors are re-gated on every graph rebuild,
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
	ObservedTypes.Append({
		FMassPhysicsCollisionSettingsFragment::StaticStruct(),
		FMassStaticMeshFragment::StaticStruct(),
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
			Context.Defer().RemoveElements<FMassNavigationRelevantFragment, FMassNavigationRelevantParameters, FMassNavigationEvaluatedTag>(Context.GetEntities());
		});
}
