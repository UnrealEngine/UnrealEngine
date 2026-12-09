// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TrackEditors/VerseEventTrackEditor.h"

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "GameFramework/Actor.h"
#include "ISequencer.h"
#include "ISequencerSection.h"
#include "MVVM/Views/ViewUtilities.h"
#include "Modules/ModuleManager.h"
#include "MovieSceneCommonHelpers.h"
#include "MovieSceneSequenceEditor.h"
#include "Sections/MovieSceneVerseEventSection.h"
#include "Sections/VerseEventSection.h"
#include "Styling/AppStyle.h"
#include "Tracks/MovieSceneVerseEventTrack.h"
#include "VerseVM/VVMVerseClass.h"

#define LOCTEXT_NAMESPACE "FVerseEventTrackEditor"

TSharedRef<ISequencerTrackEditor> FVerseEventTrackEditor::CreateTrackEditor(TSharedRef<ISequencer> InSequencer)
{
	return MakeShareable(new FVerseEventTrackEditor(InSequencer));
}

FVerseEventTrackEditor::FVerseEventTrackEditor(TSharedRef<ISequencer> InSequencer)
	: FMovieSceneTrackEditor(InSequencer)
{
}

FText FVerseEventTrackEditor::GetDisplayName() const
{
	return LOCTEXT("DisplayName", "Verse");
}

void FVerseEventTrackEditor::BuildObjectBindingTrackMenu(FMenuBuilder& MenuBuilder, const TArray<FGuid>& ObjectBindings, const UClass* ObjectClass)
{
	TSharedPtr<ISequencer> Sequencer = GetSequencer();
	if (!Sequencer)
	{
		return;
	}

	UMovieSceneSequence* RootSceneSequence = Sequencer->GetRootMovieSceneSequence();
	FMovieSceneSequenceEditor* SequenceEditor = FMovieSceneSequenceEditor::Find(RootSceneSequence);

	if (!SequenceEditor || !SequenceEditor->SupportsEvents(RootSceneSequence))
	{
		return;
	}

	UMovieSceneSequence* FocusedSequence = Sequencer->GetFocusedMovieSceneSequence();
	UMovieScene* FocusedMovieScene = FocusedSequence->GetMovieScene();

	bool bHasAnyVerseClass = false;
	for (const FGuid& ObjectBinding : ObjectBindings)
	{
		const FMovieScenePossessable* Possessable = FocusedMovieScene->FindPossessable(ObjectBinding);
		const UClass* PossessableObjectClass = MovieSceneHelpers::GetBoundObjectClass(FocusedSequence, ObjectBinding);
		if (Cast<UVerseClass>(PossessableObjectClass))
		{
			bHasAnyVerseClass = true;
			break;
		}
	}

	if (bHasAnyVerseClass)
	{
		MenuBuilder.AddSubMenu(
			LOCTEXT("AddObjectBindingVerseEventTrack", "Verse"),
			LOCTEXT("AddObjectBindingVerseEventTooltip", "Adds a new track that can call Verse functions on this object binding."),
			FNewMenuDelegate::CreateRaw(this, &FVerseEventTrackEditor::AddVerseEventSubMenu, ObjectBindings)
		);
	}
}

bool FVerseEventTrackEditor::SupportsType(TSubclassOf<UMovieSceneTrack> Type) const
{
	return (Type == UMovieSceneVerseEventTrack::StaticClass());
}

bool  FVerseEventTrackEditor::SupportsSequence(UMovieSceneSequence* InSequence) const
{
	if (InSequence)
	{
		ETrackSupport TrackSupported = InSequence->IsTrackSupported(UMovieSceneVerseEventTrack::StaticClass());
		return TrackSupported != ETrackSupport::NotSupported;
	}
	return false;
}

const FSlateBrush* FVerseEventTrackEditor::GetIconBrush() const
{
	return FAppStyle::GetBrush("Sequencer.Tracks.Event");
}

TSharedRef<ISequencerSection> FVerseEventTrackEditor::MakeSectionInterface(UMovieSceneSection& SectionObject, UMovieSceneTrack& Track, FGuid ObjectBinding)
{
	return MakeShared<FVerseEventSection>(SectionObject, GetSequencer());
}

void FVerseEventTrackEditor::AddVerseEventSubMenu(FMenuBuilder& MenuBuilder, TArray<FGuid> ObjectBindings)
{
	MenuBuilder.AddMenuEntry(
		LOCTEXT("AddNewSection", "Verse"),
		LOCTEXT("AddNewSectionTooltip", "Adds a new section that can call Verse functions at specific times"),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateRaw(this, &FVerseEventTrackEditor::HandleAddEventTrackMenuEntryExecute, ObjectBindings))
	);
}

void FVerseEventTrackEditor::HandleAddEventTrackMenuEntryExecute(TArray<FGuid> InObjectBindingIDs)
{
	TSharedPtr<ISequencer> Sequencer = GetSequencer();
	UMovieScene* FocusedMovieScene = GetFocusedMovieScene();
	if (!Sequencer || !FocusedMovieScene || FocusedMovieScene->IsReadOnly())
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("AddEventTrack_Transaction", "Add Event Track"));
	FocusedMovieScene->Modify();

	TArray<UMovieSceneVerseEventTrack*> NewTracks;

	for (FGuid InObjectBindingID : InObjectBindingIDs)
	{
		if (InObjectBindingID.IsValid())
		{
			UMovieSceneVerseEventTrack* NewObjectTrack = FocusedMovieScene->AddTrack<UMovieSceneVerseEventTrack>(InObjectBindingID);
			NewTracks.Add(NewObjectTrack);
			Sequencer->OnAddTrack(NewObjectTrack, InObjectBindingID);
		}
	}

	if (!NewTracks.Num())
	{
		UMovieSceneVerseEventTrack* NewTrack = FocusedMovieScene->AddTrack<UMovieSceneVerseEventTrack>();
		NewTracks.Add(NewTrack);
		Sequencer->OnAddTrack(NewTrack, FGuid());
	}

	for (UMovieSceneVerseEventTrack* NewTrack : NewTracks)
	{
		CreateNewSection(NewTrack, 0, false);
		NewTrack->SetDisplayName(LOCTEXT("TrackName", "Verse"));
	}
}

void FVerseEventTrackEditor::CreateNewSection(UMovieSceneTrack* Track, int32 RowIndex, bool bSelect)
{
	TSharedPtr<ISequencer> SequencerPtr = GetSequencer();
	if (SequencerPtr.IsValid())
	{
		UMovieScene* FocusedMovieScene = GetFocusedMovieScene();
		FQualifiedFrameTime CurrentTime = SequencerPtr->GetLocalTime();

		FScopedTransaction Transaction(LOCTEXT("CreateNewSection_Transaction", "Add Verse Section"));

		UMovieSceneVerseEventSection* NewSection = NewObject<UMovieSceneVerseEventSection>(Track, NAME_None, RF_Transactional);

		int32 OverlapPriority = 0;
		for (UMovieSceneSection* Section : Track->GetAllSections())
		{
			if (Section->GetRowIndex() >= RowIndex)
			{
				Section->SetRowIndex(Section->GetRowIndex() + 1);
			}
			OverlapPriority = FMath::Max(Section->GetOverlapPriority() + 1, OverlapPriority);
		}

		Track->Modify();

		NewSection->SetRange(TRange<FFrameNumber>::All());
		NewSection->SetOverlapPriority(OverlapPriority);
		NewSection->SetRowIndex(RowIndex);

		Track->AddSection(*NewSection);
		Track->UpdateEasing();

		if (bSelect)
		{
			SequencerPtr->EmptySelection();
			SequencerPtr->SelectSection(NewSection);
			SequencerPtr->ThrobSectionSelection();
		}

		SequencerPtr->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemAdded);
	}
}

#undef LOCTEXT_NAMESPACE

