// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassNetClientMovementProcessor.h"
#include "MassNetRepresentationFragments.h"
#include "Mass/EntityFragments.h"
#include "MassMovementFragments.h"
#include "MassRepresentationFragments.h"
#include "MassExecutionContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassNetClientMovementProcessor)

UMassNetClientMovementProcessor::UMassNetClientMovementProcessor()
	: EntityQuery(*this)
{
	// Client-only - the server runs the real simulation.
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::Client);

	// Run in the Movement group, after forces are applied.
	// This ensures the ISM update processor (which runs in Representation, after Movement)
	// reads the interpolated position.
	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::Movement;

	// Off-GT-capable: this processor writes FTransformFragment, but does so through the
	// query/dependency solver (ConfigureQueries declares FTransformFragment ReadWrite), so
	// the solver can serialize it against other query-visible transform writers. CAUTION:
	// the MassIrisReplication core client apply path also writes these same transforms via a
	// queryless memcpy the dependency solver cannot see. Today the two are kept apart by
	// intra-phase ordering: UMassNetClientApplyProcessor (no group, early in PrePhysics) runs
	// before the Movement group (also PrePhysics); if this processor is ever scheduled off-GT in
	// parallel with that apply path, the unsolvable overlap on FTransformFragment becomes a
	// data race. Keep the ordering separation (or surface the core write to the solver) before
	// relaxing this.
	bRequiresGameThreadExecution = false;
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
		const float DeltaTime = ExecutionContext.GetDeltaTimeSeconds();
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
