// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSequencerSelection.h"
#include "DoodleSceneProvider.h"
#include "DoodleSceneProviderRegistry.h"
#include "Engine/World.h"
#include "ISequencer.h"
#include "MovieSceneBindingReferences.h"
#include "MovieSceneDoodleBinding.h"
#include "MovieSceneSequence.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

bool bEditSelection = false;
FAutoConsoleVariableRef CVarEditSelection(TEXT("Doodle.Sequencer.EditSelection")
	, bEditSelection
	, TEXT("If enabled, selecting doodle bindings in sequencer will open them for edit in the doodle canvas.")
	, ECVF_Default);

} // Anonymous namespace
} // Private

FSequencerSelection::FSequencerSelection(const TSharedRef<ISequencer>& InSequencer)
	: SequencerWeak(InSequencer)
{
	SelectionChangedHandle = InSequencer->GetSelectionChangedObjectGuids().AddRaw(this, &FSequencerSelection::OnSelectionChangedObjectGuids);
	CloseHandle = InSequencer->OnCloseEvent().AddRaw(this, &FSequencerSelection::OnSequencerClosed);
}

FSequencerSelection::~FSequencerSelection()
{
	if (const TSharedPtr<ISequencer> Sequencer = SequencerWeak.Pin())
	{
		Sequencer->GetSelectionChangedObjectGuids().Remove(SelectionChangedHandle);
		Sequencer->OnCloseEvent().Remove(CloseHandle);
	}

	ClearActiveProviders();
}

bool FSequencerSelection::IsValid() const
{
	return SequencerWeak.IsValid();
}

TSharedPtr<ISequencer> FSequencerSelection::GetSequencer() const
{
	return SequencerWeak.Pin();
}

void FSequencerSelection::OnSelectionChangedObjectGuids(TArray<FGuid> InSelectedGuids)
{
	if (!Private::bEditSelection)
	{
		return;
	}

	const TSharedPtr<ISequencer> Sequencer = SequencerWeak.Pin();
	if (!Sequencer.IsValid())
	{
		return;
	}

	TArray<TWeakInterfacePtr<const IDoodleSceneObjectProvider>> ActiveProviders;

	if (const UMovieSceneSequence* const Sequence = Sequencer->GetFocusedMovieSceneSequence())
	{
		if (const FMovieSceneBindingReferences* const BindingReferences = Sequence->GetBindingReferences())
		{
			for (const FGuid& SelectedGuid : InSelectedGuids)
			{
				for (const FMovieSceneBindingReference& BindingReference : BindingReferences->GetReferences(SelectedGuid))
				{
					if (const UMovieSceneDoodleBinding* const DoodleBinding = Cast<UMovieSceneDoodleBinding>(BindingReference.CustomBinding))
					{
						ActiveProviders.AddUnique(DoodleBinding);
					}
				}
			}
		}
	}

	UObject* const Scope = GetProviderScope();
	if (LastScopeWeak != Scope)
	{
		ClearActiveProviders();
	}

	// Replace the existing providers for the given scope with these new ones.
	FSceneProviderRegistry::Get().SetActiveProviders(Scope, ActiveProviders);
	LastScopeWeak = Scope;
}

void FSequencerSelection::OnSequencerClosed(TSharedRef<ISequencer> InSequencer)
{
	ClearActiveProviders();
}

void FSequencerSelection::ClearActiveProviders()
{
	if (UObject* const LastScope = LastScopeWeak.Get())
	{
		FSceneProviderRegistry::Get().SetActiveProviders(LastScope, {});
	}
	LastScopeWeak.Reset();
}

UObject* FSequencerSelection::GetProviderScope() const
{
	const TSharedPtr<ISequencer> Sequencer = SequencerWeak.Pin();
	UObject* const PlaybackContext = Sequencer.IsValid() ? Sequencer->GetPlaybackContext() : nullptr;
	return PlaybackContext ? PlaybackContext->GetWorld() : nullptr;
}

} // UE::Doodle
