// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieGraphAccumulationDOFModifier.h"

#include "AccumulationDOFComponent.h"
#include "Camera/CameraActor.h"
#include "EngineUtils.h"

FMovieGraphAccumulationDOFModifier_ComponentState::FMovieGraphAccumulationDOFModifier_ComponentState(UAccumulationDOFComponent* InComponent)
	: DOFComponent(InComponent)
{
	if (DOFComponent.IsValid())
	{
		bEnableAccumulationDepthOfField = DOFComponent->IsActive();
		NumSamples = DOFComponent->NumSamples;
		DOFSplatSize = DOFComponent->DOFSplatSize;
	}
}

void UMovieGraphAccumulationDOFModifier::ApplyModifier(const UWorld* World)
{
	OriginalComponentState.Reset();

	for (TActorIterator<ACameraActor> It(World); It; ++It)
	{
		const ACameraActor* CameraActor = *It;
		if (!CameraActor)
		{
			continue;
		}

		UAccumulationDOFComponent* AccumulationDOFComponent = CameraActor->FindComponentByClass<UAccumulationDOFComponent>();
		if (!AccumulationDOFComponent)
		{
			continue;
		}

		// Found an Accumulation DOF component. First, cache its current state.
		OriginalComponentState.Add(FMovieGraphAccumulationDOFModifier_ComponentState(AccumulationDOFComponent));

		// Second, apply new state.
		{
			if (bOverride_EnableDOFComponents)
			{
				if (EnableDOFComponents.Type == EMovieGraphAccumulationDOFEnableType::CustomValue)
				{
					AccumulationDOFComponent->SetActive(EnableDOFComponents.Value);
				}
			}

			if (bOverride_NumSamples)
			{
				AccumulationDOFComponent->NumSamples = NumSamples;
			}

			if (bOverride_DOFSplatSize)
			{
				AccumulationDOFComponent->DOFSplatSize = DOFSplatSize;
			}
		}

		AccumulationDOFComponent->MarkRenderStateDirty();
	}
}

void UMovieGraphAccumulationDOFModifier::UndoModifier()
{
	for (const FMovieGraphAccumulationDOFModifier_ComponentState& ComponentState : OriginalComponentState)
	{
		if (UAccumulationDOFComponent* CachedDOFComponent = ComponentState.DOFComponent.Get())
		{
			if (bOverride_EnableDOFComponents)
			{
				CachedDOFComponent->SetActive(ComponentState.bEnableAccumulationDepthOfField);
			}

			if (bOverride_NumSamples)
			{
				CachedDOFComponent->NumSamples = ComponentState.NumSamples;
			}

			if (bOverride_DOFSplatSize)
			{
				CachedDOFComponent->DOFSplatSize = ComponentState.DOFSplatSize;
			}

			CachedDOFComponent->MarkRenderStateDirty();
		}
	}
	
	OriginalComponentState.Reset();
}

FText UMovieGraphAccumulationDOFModifier::GetModifierName()
{
	static const FText ModifierName = NSLOCTEXT("MovieGraph", "AccumulationDOFModifierName", "Accumulation DOF");
	return ModifierName;
}
