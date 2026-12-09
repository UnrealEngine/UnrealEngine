// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntitySkeletonEasingModifierUAFProcessor.h"

#include "Mass/EntitySkeletonModifierSystemFragment.h"
#include "Mass/ExecutionContext.h"
#include "Mass/EntityEasingModifierSampledEasingProcessor.h"
#include "Mass/EntityEasingModifierSampledEasingFragment.h"
#include "AnimNode/UAFRunAnimNodeComponent.h"
#include "Module/ModuleTaskContext.h"
#include "Module/UAFWeakSystemReference.h"

UEntitySkeletonEasingModifierUAFProcessor::UEntitySkeletonEasingModifierUAFProcessor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, EntityQuery(*this)
{
	bRequiresGameThreadExecution = false;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::All);
	ExecutionOrder.ExecuteAfter.Add(UEntityEasingModifierSampledEasingProcessor::StaticClass()->GetFName());
}

void UEntitySkeletonEasingModifierUAFProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FEntityEasingModifierSampledEasingFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FEntitySkeletonModifierSystemFragment>(EMassFragmentAccess::ReadOnly);
}

void UEntitySkeletonEasingModifierUAFProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	const UObject* EntityManagerOwner = ExecutionContext.GetEntityManagerChecked().GetOwner();
	check(EntityManagerOwner);

	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[this](FMassExecutionContext& Context)
		{
			TConstArrayView<FEntityEasingModifierSampledEasingFragment> EasingFragments = Context.GetFragmentView<FEntityEasingModifierSampledEasingFragment>();
			TConstArrayView<FEntitySkeletonModifierSystemFragment> SystemFragments = Context.GetFragmentView<FEntitySkeletonModifierSystemFragment>();
			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				const FEntityEasingModifierSampledEasingFragment& EasingFragment = EasingFragments[EntityIt];
				const FEntitySkeletonModifierSystemFragment& SystemFragment = SystemFragments[EntityIt];

				const float CurrentParameter = EasingFragment.Result;

				// Drive the easing entry's blend weight variable directly (weak access, this runs on a worker thread).
				const FUAFWeakSystemReference EntrySystemRef(SystemFragment.System);
				if (EntrySystemRef.IsValid())
				{
					EntrySystemRef.QueueTask([CurrentParameter](const UE::UAF::FModuleTaskContext& InContext)
					{
						InContext.AccessVariable<float>(FUAFRunAnimNodeData::GetWeightVariableReference(), [CurrentParameter](float& InWeight)
						{
							InWeight = CurrentParameter;
						});
					});
				}
			}
		});
}
