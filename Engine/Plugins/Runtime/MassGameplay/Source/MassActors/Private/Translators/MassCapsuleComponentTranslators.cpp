// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Translators/MassCapsuleComponentTranslators.h"
#include "Translators/MassTransformHeightAboveFeetFragment.h"
#include "MassCommonTypes.h"
#include "Mass/EntityManager.h"
#include "Mass/ExecutionContext.h"
#include "Components/CapsuleComponent.h"


//----------------------------------------------------------------------//
// UMassCapsuleTransformToMassTranslator
//----------------------------------------------------------------------//

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassCapsuleComponentTranslators)
UMassCapsuleTransformToMassTranslator::UMassCapsuleTransformToMassTranslator()
	: EntityQuery(*this)
{
	ExecutionFlags = (int32)EProcessorExecutionFlags::AllNetModes;
	RequiredTags.Add<FMassCapsuleTransformCopyToMassTag>();
	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::SyncWorldToMass;
	// @todo won't be required anymore once component ticking is run through Mass, or Mass has a way to synchronize with that.
	// Same comment to all the component translators
	bRequiresGameThreadExecution = true;
}

void UMassCapsuleTransformToMassTranslator::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	AddRequiredTagsToQuery(EntityQuery);
	EntityQuery.AddRequirement<FCapsuleComponentWrapperFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassTransformHeightAboveFeetFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
}

void UMassCapsuleTransformToMassTranslator::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [this](FMassExecutionContext& Context)
		{
			const TConstArrayView<FCapsuleComponentWrapperFragment> CapsuleComponentList = Context.GetFragmentView<FCapsuleComponentWrapperFragment>();
			const TArrayView<FTransformFragment> LocationList = Context.GetMutableFragmentView<FTransformFragment>();
			const TArrayView<FMassTransformHeightAboveFeetFragment> HeightAboveFeetList = Context.GetMutableFragmentView<FMassTransformHeightAboveFeetFragment>();
			const bool bFeetLocationSynced = Context.DoesArchetypeHaveTag<FMassFeetLocationSyncTag>();
			for (int i = 0; i < CapsuleComponentList.Num(); ++i)
			{
				FTransform& Transform = LocationList[i].GetMutableTransform();
				if (const UCapsuleComponent* CapsuleComp = CapsuleComponentList[i].Component.Get())
				{
					if (bFeetLocationSynced)
					{
						Transform.SetRotation(CapsuleComp->GetComponentQuat());
						if (HeightAboveFeetList.Num() > 0)
						{
							HeightAboveFeetList[i].Height = 0.f;
						}
					}
					else
					{
						Transform = CapsuleComp->GetComponentTransform();
						if (HeightAboveFeetList.Num() > 0)
						{
							// The scale can be negative, e.g. mirrored, but the capsule's extent isn't.
							HeightAboveFeetList[i].Height = FMath::Abs(CapsuleComp->GetScaledCapsuleHalfHeight());
						}
					}
				}
				else if (HeightAboveFeetList.Num() > 0 && HeightAboveFeetList[i].Height != 0.f)
				{
					// The capsule is gone, so nothing copies its center any more: back to the feet, where Mass movement keeps the transform.
					Transform.AddToTranslation(FVector(0., 0., -HeightAboveFeetList[i].Height));
					HeightAboveFeetList[i].Height = 0.f;
				}
			}
		});
}

//----------------------------------------------------------------------//
// UMassTransformToActorCapsuleTranslator
//----------------------------------------------------------------------//
UMassTransformToActorCapsuleTranslator::UMassTransformToActorCapsuleTranslator()
	: EntityQuery(*this)
{
	ExecutionFlags = (int32)EProcessorExecutionFlags::AllNetModes;
	RequiredTags.Add<FMassCapsuleTransformCopyToActorTag>();
	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::UpdateWorldFromMass;
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Movement);
	bRequiresGameThreadExecution = true;
}

void UMassTransformToActorCapsuleTranslator::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	AddRequiredTagsToQuery(EntityQuery);
	EntityQuery.AddRequirement<FCapsuleComponentWrapperFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassTransformHeightAboveFeetFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	EntityQuery.RequireMutatingWorldAccess(); // due to mutating World by setting component transform
}

void UMassTransformToActorCapsuleTranslator::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [this](FMassExecutionContext& Context)
		{
			const TArrayView<FCapsuleComponentWrapperFragment> CapsuleComponentList = Context.GetMutableFragmentView<FCapsuleComponentWrapperFragment>();
			const TConstArrayView<FTransformFragment> LocationList = Context.GetFragmentView<FTransformFragment>();
			const TConstArrayView<FMassTransformHeightAboveFeetFragment> HeightAboveFeetList = Context.GetFragmentView<FMassTransformHeightAboveFeetFragment>();
			for (int i = 0; i < CapsuleComponentList.Num(); ++i)
			{
				if (UCapsuleComponent* CapsuleComp = CapsuleComponentList[i].Component.Get())
				{
					// The capsule's center is its half height above the feet, and the transform is above them by its height above the feet.
					FTransform CapsuleTransform = LocationList[i].GetTransform();
					if (HeightAboveFeetList.Num() > 0)
					{
						const float Lift = FMath::Abs(CapsuleComp->GetScaledCapsuleHalfHeight()) - HeightAboveFeetList[i].Height;
						CapsuleTransform.AddToTranslation(FVector(0., 0., Lift));
					}
					CapsuleComp->SetWorldTransform(CapsuleTransform, /*bSweep=*/false);
				}
			}
		});
}
