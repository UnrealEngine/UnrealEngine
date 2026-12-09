// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mass/EntityEasingModifierSampledEasingProcessor.h"

#include "Mass/ExecutionContext.h"
#include "Mass/EntityEasingModifierFragment.h"
#include "Mass/EntityEasingModifierProcessor.h"
#include "Mass/EntityEasingModifierSampledEasingFragment.h"

UEntityEasingModifierSampledEasingProcessor::UEntityEasingModifierSampledEasingProcessor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, EntityQuery(*this)
{
	bRequiresGameThreadExecution = false;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::All);
	ExecutionOrder.ExecuteAfter.Add(UEntityEasingModifierProcessor::StaticClass()->GetFName());
}

void UEntityEasingModifierSampledEasingProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FEntityEasingModifierFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FEntityEasingModifierSampledEasingFragment>(EMassFragmentAccess::ReadWrite);
}

void UEntityEasingModifierSampledEasingProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	const UObject* EntityManagerOwner = ExecutionContext.GetEntityManagerChecked().GetOwner();
	check(EntityManagerOwner);

	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[](FMassExecutionContext& Context)
		{
			TConstArrayView<FEntityEasingModifierFragment> ModifierFragments = Context.GetFragmentView<FEntityEasingModifierFragment>();
			TArrayView<FEntityEasingModifierSampledEasingFragment> SampledFragments = Context.GetMutableFragmentView<FEntityEasingModifierSampledEasingFragment>();

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				const FEntityEasingModifierFragment& ModifierFragment = ModifierFragments[EntityIt];
				FEntityEasingModifierSampledEasingFragment& SampledFragment = SampledFragments[EntityIt];

				const float InResult = SampledFragment.EaseIn.Evaluate(ModifierFragment.CurrentInParameter);
				const float OutResult = SampledFragment.EaseOut.Evaluate(ModifierFragment.CurrentOutParameter);
				SampledFragment.Result = InResult * OutResult;
			}
		});
}