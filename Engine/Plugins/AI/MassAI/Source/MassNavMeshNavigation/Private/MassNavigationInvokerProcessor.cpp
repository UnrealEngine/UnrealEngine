// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassNavigationInvokerProcessor.h"
#include "AI/MassEngineNavigationUtils.h"
#include "Containers/ArrayView.h"
#include "MassCommonFragments.h"
#include "MassCommonTypes.h"
#include "Mass/ExecutionContext.h"
#include "MassNavigationInvokerFragments.h"
#include "NavigationSystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassNavigationInvokerProcessor)

UMassNavigationInvokerProcessor::UMassNavigationInvokerProcessor()
	: EntityQuery(*this)
{
	ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::AllNetModes);
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Movement);
	// UNavigationSystemV1 is game-thread only.
	bRequiresGameThreadExecution = true;
}

EProcessorExecutionFlags UMassNavigationInvokerProcessor::GetExecutionFlagsInternal(const TNotNull<const UObject*> Owner) const
{
	return UE::Mass::Navigation::PruneClientExecutionFlagIfNeeded(Owner, Super::GetExecutionFlagsInternal(Owner));
}

void UMassNavigationInvokerProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddConstSharedRequirement<FMassNavigationInvokerParameters>(EMassFragmentPresence::All);
}

void UMassNavigationInvokerProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	// A world has no UNavigationSystemV1 when its NavigationSystemConfig names no class or another system; nothing can be invoked there.
	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Context.GetWorld());
	if (NavSys == nullptr)
	{
		return;
	}

	// With invoker-centric generation off, nothing reads the set, so drop it rather than leave stale locations for a later switch-on.
	if (!NavSys->IsActiveTilesGenerationEnabled())
	{
		NavSys->RemoveRawInvokers(this);
		return;
	}

	// The set is pushed every frame although UpdateInvokers reads it only once per ActiveTilesUpdateInterval: pacing the push on that
	// interval would leave the read up to one extra interval stale. The cost is one record copy per entity per frame; revisit if a
	// profile shows this processor on the frame budget.

	// TODO: Merge the records of entities that share a tile cell; ARecastNavMesh::UpdateActiveTiles scans a tile box per record, so a
	// dense crowd pays that scan once per entity.
	Invokers.Reset();
	EntityQuery.ForEachEntityChunk(Context, [this](FMassExecutionContext& ChunkContext)
	{
		const FMassNavigationInvokerParameters& Parameters = ChunkContext.GetConstSharedFragment<FMassNavigationInvokerParameters>();
		const TConstArrayView<FTransformFragment> TransformList = ChunkContext.GetFragmentView<FTransformFragment>();

		for (FMassExecutionContext::FEntityIterator EntityIt = ChunkContext.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			Invokers.Emplace(TransformList[EntityIt].GetTransform().GetLocation(), Parameters.GenerationRadius, Parameters.RemovalRadius
				, Parameters.SupportedAgents, Parameters.Priority);
		}
	});

	if (Invokers.IsEmpty())
	{
		NavSys->RemoveRawInvokers(this);
	}
	else
	{
		NavSys->SetRawInvokers(this, Invokers);
	}
}
