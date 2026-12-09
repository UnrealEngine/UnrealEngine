// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassNetClientMovementProcessor.h"
#include "MassNetRepresentationFragments.h"
#include "Mass/EntityFragments.h"
#include "MassMovementFragments.h"
#include "MassRepresentationFragments.h"
#include "Mass/ExecutionContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassNetClientMovementProcessor)

namespace UE::Mass::Net::ClientMovement
{
	// Upper bound on the dead-reckoning integration step (seconds). Caps a single hitch; see the
	// clamp site in Execute for the cumulative-drift caveat.
	static constexpr float MaxExtrapolationStepSeconds = 1.0f / 15.0f;
}

UMassNetClientMovementProcessor::UMassNetClientMovementProcessor()
	: EntityQuery(*this)
{
	// Client-only - the server runs the real simulation.
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::Client);

	// Run in the Movement group, after forces are applied.
	// This ensures the ISM update processor (which runs in Representation, after Movement)
	// reads the interpolated position.
	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::Movement;

	// Game-thread-bound on purpose. This processor writes FTransformFragment, and the
	// MassIrisReplication core client apply path (UMassNetClientApplyProcessor) writes those same
	// transforms via a queryless memcpy the dependency solver cannot see. If this were scheduled
	// off-GT it could run in parallel with that apply path, and the unsolvable overlap on
	// FTransformFragment would be a data race. Pinning to the game thread serializes the two against
	// the core apply path's GT execution. Revisit (off-GT + an explicit ExecuteAfter, or surfacing
	// the core write to the solver) only as a measured optimization, not by default.
	bRequiresGameThreadExecution = true;
}

void UMassNetClientMovementProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassRepresentationFragment>(EMassFragmentAccess::ReadOnly);

	// Only process our net-replicated entities on clients.
	EntityQuery.AddTagRequirement<FMassNetClientActorReplicatedTag>(EMassFragmentPresence::All);

	EntityQuery.RegisterWithProcessor(*this);
}

void UMassNetClientMovementProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [](FMassExecutionContext& ExecutionContext)
	{
		// Clamp the per-tick extrapolation step so a frame hitch (or a long pause between server
		// updates) can't integrate one giant displacement and teleport a crowd entity across the map.
		// This bounds a single step only; a full "stop extrapolating after N seconds without a server
		// update" budget needs a per-entity last-update timestamp and is deferred.
		const float DeltaTime = FMath::Min(ExecutionContext.GetDeltaTimeSeconds(), UE::Mass::Net::ClientMovement::MaxExtrapolationStepSeconds);
		const TArrayView<FTransformFragment> TransformList = ExecutionContext.GetMutableFragmentView<FTransformFragment>();
		const TConstArrayView<FMassVelocityFragment> VelocityList = ExecutionContext.GetFragmentView<FMassVelocityFragment>();
		const TConstArrayView<FMassRepresentationFragment> CurrentRepresentations = ExecutionContext.GetFragmentView<FMassRepresentationFragment>();

		for (FMassExecutionContext::FEntityIterator EntityIt = ExecutionContext.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			// Skip entities with actor representation - their movement is driven
			// by the server via standard Iris actor replication, not by us.
			if (UE::Mass::Representation::IsValidActorRepresentation(CurrentRepresentations[EntityIt].CurrentRepresentation))
			{
				continue;
			}

			const FVector& Velocity = VelocityList[EntityIt].Value;
			if (!Velocity.IsNearlyZero())
			{
				FTransform& Transform = TransformList[EntityIt].GetMutableTransform();
				Transform.SetTranslation(Transform.GetTranslation() + Velocity * DeltaTime);

				// 2D heading from horizontal velocity. This overwrites rotation every frame
				// for below-actor-threshold entities, so any future replicated fragment that
				// ships orientation (aim, head direction, prone) is silently discarded here.
				// Acceptable for the current crowd-entity scope (no per-entity replicated
				// orientation); revisit when adding such a fragment.
				const FVector Velocity2D(Velocity.X, Velocity.Y, 0.0);
				if (!Velocity2D.IsNearlyZero())
				{
					Transform.SetRotation(Velocity2D.ToOrientationQuat());
				}
			}
		}
	});

}
