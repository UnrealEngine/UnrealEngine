// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCharacterVisInitTestTypes.h"

#include "Mass/ExecutionContext.h"
#include "Engine/World.h"
#include "MassCharacterFragments.h"
#include "MassCharacterSubsystem.h"
#include "MassNetworkFragments.h"
#include "MassRepresentationFragments.h"
#include "MassRepresentationSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassCharacterVisInitTestTypes)

UMassCharacterBindVisualizationTestProcessor::UMassCharacterBindVisualizationTestProcessor()
	: EntityQuery(*this)
{
	ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::AllNetModes);
	// Tests run it by hand.
	bAutoRegisterWithProcessingPhases = false;
	bRequiresGameThreadExecution = true;
}

const UE::MassCharacters::Tests::VisInit::FBindTestRecord* UMassCharacterBindVisualizationTestProcessor::FindRecord(
	const FMassEntityHandle Entity) const
{
	return Records.Find(Entity);
}

void UMassCharacterBindVisualizationTestProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassCharacterVisualizationFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassRepresentationFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassNetworkIDFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	EntityQuery.AddSubsystemRequirement<UMassCharacterSubsystem>(EMassFragmentAccess::ReadWrite);

	ProcessorRequirements.AddSubsystemRequirement<UMassRepresentationSubsystem>(EMassFragmentAccess::ReadWrite);
}

void UMassCharacterBindVisualizationTestProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	Records.Reset();
	EntityQuery.ForEachEntityChunk(Context, [this](FMassExecutionContext& ChunkContext)
	{
		UMassCharacterSubsystem& CharacterSubsystem = ChunkContext.GetMutableSubsystemChecked<UMassCharacterSubsystem>();
		const TArrayView<FMassCharacterVisualizationFragment> VisualizationList =
			ChunkContext.GetMutableFragmentView<FMassCharacterVisualizationFragment>();
		const TArrayView<FMassRepresentationFragment> RepresentationList = ChunkContext.GetMutableFragmentView<FMassRepresentationFragment>();
		const TConstArrayView<FMassNetworkIDFragment> NetIDList = ChunkContext.GetFragmentView<FMassNetworkIDFragment>();

		for (FMassExecutionContext::FEntityIterator EntityIt = ChunkContext.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			const FMassEntityHandle Entity = ChunkContext.GetEntity(EntityIt);
			const FMassNetworkIDFragment* const NetID = NetIDList.IsEmpty() ? nullptr : &NetIDList[EntityIt];

			UE::MassCharacters::Tests::VisInit::FBindTestRecord& Record = Records.Add(Entity);
			Record.Result = CharacterSubsystem.BindVisualization(Entity, VisualizationList[EntityIt], RepresentationList[EntityIt], NetID);
			Record.HandleAfterBind = VisualizationList[EntityIt].VisualizationHandle;
		}
	});
}

FSkinnedMeshInstanceVisualizationDescHandle UMassCharacterRuntimeDescriptionTestHandler::ResolveVisualizationDesc(
	TNotNull<UWorld*> World, const UObject* KeyData, EMassCharacterVisualizationStatus& OutStatus) const
{
	if (bPending)
	{
		OutStatus = EMassCharacterVisualizationStatus::Pending;
		return FSkinnedMeshInstanceVisualizationDescHandle();
	}
	const FSkinnedMeshInstanceVisualizationDescHandle Handle =
		World->GetSubsystem<UMassCharacterSubsystem>()->FindOrAddSkinnedMeshVisualizationDesc(Description);
	OutStatus = Handle.IsValid() ? EMassCharacterVisualizationStatus::Resolved : EMassCharacterVisualizationStatus::Failed;
	return Handle;
}
