// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanMassUAFProcessor.h"

#include "Mass/MetaHumanMassRepresentationSubsystem.h"
#include "MetaHumanMassUAFAnimDesc.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "MassRepresentationFragments.h"
#include "MassLODFragments.h"
#include "MassVisualizationComponent.h"
#include "MassRepresentationTypes.h"
#include "MassSkinnedMeshRepresentationTypes.h"
#include "Mass/MetaHumanMassFragments.h"
#include "Variables/AnimNextVariableReference.h"
#include "Component/AnimNextComponent.h"
#include "Animation/AnimSequence.h"
#include "Fragments/MassUAFComponentFragment.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanMassUAFProcessor)

UMetaHumanMassUAFProcessor::UMetaHumanMassUAFProcessor()
	: EntityQuery(*this)
{
	ExecutionFlags = (int32)(EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Standalone);

	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Movement);
	bRequiresGameThreadExecution = false;
}

void UMetaHumanMassUAFProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassRepresentationAnimationFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassUAFComponentWrapperFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassRepresentationFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassRepresentationLODFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddSubsystemRequirement<UMetaHumanMassRepresentationSubsystem>(EMassFragmentAccess::ReadOnly);
}

void UMetaHumanMassUAFProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [this](FMassExecutionContext& Context)
	{
		const TConstArrayView<FMassRepresentationFragment> RepresentationList = Context.GetFragmentView<FMassRepresentationFragment>();
		const TArrayView<FMassRepresentationAnimationFragment> AnimDataList = Context.GetMutableFragmentView<FMassRepresentationAnimationFragment>();
		const TConstArrayView<FMassRepresentationLODFragment> RepresentationLODList = Context.GetFragmentView<FMassRepresentationLODFragment>();

		const TConstArrayView<FMassUAFComponentWrapperFragment> UAFList = Context.GetFragmentView<FMassUAFComponentWrapperFragment>();

		const UMetaHumanMassRepresentationSubsystem& RepresentationSubsystem = Context.GetSubsystemChecked<UMetaHumanMassRepresentationSubsystem>();
		for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			const FMassRepresentationFragment& Representation = RepresentationList[EntityIt];
			if (UE::Mass::Representation::IsValidActorRepresentation(Representation.CurrentRepresentation))
			{
				const FMassUAFComponentWrapperFragment& UAFComponentWrapperFragment = UAFList[EntityIt];
				if (UUAFComponent* Component = UAFComponentWrapperFragment.Component.Get())
				{
					FAnimSequenceTrackAutoPlayData& AnimData = AnimDataList[EntityIt].AnimData;
					const FMassRepresentationLODFragment& RepresentationLOD = RepresentationLODList[EntityIt];

					// @TODO: I should cache the references instead of recreating them every frame.
					const FAnimNextVariableReference AnimSequenceReference = FAnimNextVariableReference::FromName(GET_MEMBER_NAME_CHECKED(FUAFMassAnimDesc, AnimSequence), FUAFMassAnimDesc::StaticStruct());
					const FAnimNextVariableReference AnimSequenceIndexReference = FAnimNextVariableReference::FromName(GET_MEMBER_NAME_CHECKED(FUAFMassAnimDesc, AnimSequenceIndex), FUAFMassAnimDesc::StaticStruct());
					const FAnimNextVariableReference PositionReference = FAnimNextVariableReference::FromName(GET_MEMBER_NAME_CHECKED(FUAFMassAnimDesc, Position), FUAFMassAnimDesc::StaticStruct());
					const FAnimNextVariableReference SignificanceReference = FAnimNextVariableReference::FromName(GET_MEMBER_NAME_CHECKED(FUAFMassAnimDesc, Significance), FUAFMassAnimDesc::StaticStruct());
					const FAnimNextVariableReference JustSwappedReference = FAnimNextVariableReference::FromName(GET_MEMBER_NAME_CHECKED(FUAFMassAnimDesc, JustSwapped), FUAFMassAnimDesc::StaticStruct());

					UAnimSequence* AnimSequence = nullptr;
					float Position = 0.0f;
					int32 AnimSequenceIndex = AnimData.SequenceIndex;

					// Look up resolved animation state from the visualization component.
					// Populated during EndVisualChanges() where ISKM track data is already hot in cache.
					if (UMassVisualizationComponent* VizComp = RepresentationSubsystem.GetVisualizationComponent())
					{
						if (const FMassSkinnedMeshResolvedAnimState* State = VizComp->FindResolvedAnimState(Context.GetEntity(EntityIt)))
						{
							AnimSequence = State->AnimSequence.Get();
							Position = State->Position;
							AnimSequenceIndex = State->SequenceIndex;
						}
					}

					// First frame of the ISKM->Actor swap. Initialize UAF state with whatever ISKM is using.
					if (Representation.CurrentRepresentation != Representation.PrevRepresentation)
					{
						Component->SetVariable(AnimSequenceReference, AnimSequence);
						Component->SetVariable(AnimSequenceIndexReference, AnimSequenceIndex);
						Component->SetVariable(PositionReference, Position);

						// We purposely set this to true. It's up to the UAF system to say it's "done"
						Component->SetVariable(JustSwappedReference, true);
					}
					// Subsequent frames of UAF. Need to populate ISKM fragment data with the current state of UAF.
					else
					{
						Component->GetVariable(AnimSequenceIndexReference, AnimData.SequenceIndex);
						Component->GetVariable(PositionReference, AnimData.Position);
						AnimData.BlendTime = 0.0f;
					}

					Component->SetVariable(SignificanceReference, RepresentationLOD.LODSignificance);
				}
			}
		}
	});
}
