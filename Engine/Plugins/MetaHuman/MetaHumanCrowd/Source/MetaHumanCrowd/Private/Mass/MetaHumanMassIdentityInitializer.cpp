// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanMassIdentityInitializer.h"

#include "Mass/MetaHumanMassRepresentationSubsystem.h"
#include "MassExecutionContext.h"
#include "MassRepresentationFragments.h"
#include "Mass/MetaHumanMassFragments.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanMassIdentityInitializer)

struct FMetaHumanAppearanceSharedFragment;

//----------------------------------------------------------------------//
//  UMetaHumanMassIdentityInitializer
//----------------------------------------------------------------------//
UMetaHumanMassIdentityInitializer::UMetaHumanMassIdentityInitializer()
	: EntityQuery(*this)
{
	ObservedTypes.Add(FMassRepresentationFragment::StaticStruct());
	ObservedOperations = EMassObservedOperationFlags::Add;
	ExecutionFlags = (int32)EProcessorExecutionFlags::AllNetModes;
}

void UMetaHumanMassIdentityInitializer::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassRepresentationFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::All);
	EntityQuery.AddRequirement<FMetaHumanMassIdentityFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::All);
	EntityQuery.AddSharedRequirement<FMetaHumanAppearanceSharedFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::All);
	EntityQuery.AddSubsystemRequirement<UMetaHumanMassRepresentationSubsystem>(EMassFragmentAccess::ReadWrite);
}

void UMetaHumanMassIdentityInitializer::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [this](FMassExecutionContext& Context)
	{
		const UMetaHumanMassRepresentationSubsystem& MHRepresentationSubsystem = Context.GetSubsystemChecked<UMetaHumanMassRepresentationSubsystem>();
		FMetaHumanAppearanceSharedFragment& AppearanceFragment = Context.GetMutableSharedFragment<FMetaHumanAppearanceSharedFragment>();
		const TArrayView<FMassRepresentationFragment> RepresentationList = Context.GetMutableFragmentView<FMassRepresentationFragment>();
		const TArrayView<FMetaHumanMassIdentityFragment> IdentityFragmentList = Context.GetMutableFragmentView<FMetaHumanMassIdentityFragment>();

		if (!AppearanceFragment.AssignedAppearanceIndices.IsEmpty())
		{
			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				AppearanceFragment.CurrentIndex = (AppearanceFragment.CurrentIndex + 1) % AppearanceFragment.AssignedAppearanceIndices.Num();
				// TODO - map to MHI to use with actor
				const uint32 MHIIndex = AppearanceFragment.AssignedAppearanceIndices[AppearanceFragment.CurrentIndex];
				IdentityFragmentList[EntityIt].AppearanceIndex = MHIIndex;
				RepresentationList[EntityIt].SkinnedMeshDescHandle = MHRepresentationSubsystem.GetSkinnedMeshInstanceByAppearanceId(MHIIndex);

			}
		}
	});
}
