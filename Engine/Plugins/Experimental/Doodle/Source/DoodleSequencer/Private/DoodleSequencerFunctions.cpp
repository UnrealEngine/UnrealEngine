// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSequencerFunctions.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "DoodleScene.h"
#include "ISequencer.h"
#include "Misc/FrameNumber.h"
#include "Misc/QualifiedFrameTime.h"
#include "MovieScene.h"
#include "MovieSceneDoodleBinding.h"
#include "ScopedTransaction.h"
#include "Sections/MovieSceneFloatSection.h"
#include "SequencerUtilities.h"
#include "Templates/SharedPointer.h"
#include "Tracks/MovieSceneFloatTrack.h"

#define LOCTEXT_NAMESPACE "DoodleSequencerFunctions"

namespace UE::Doodle
{

void CreateDoodleBinding(TWeakPtr<ISequencer> InSequencerWeak)
{
	const TSharedPtr<ISequencer> Sequencer = InSequencerWeak.Pin();
	if (!Sequencer.IsValid())
	{
		return;
	}

	UMovieSceneSequence* const Sequence = Sequencer->GetFocusedMovieSceneSequence();
	if (!Sequence)
	{
		return;
	}

	UMovieScene* const MovieScene = Sequence->GetMovieScene();
	if (!MovieScene)
	{
		return;
	}

	UMovieSceneDoodleBinding* const CustomBindingCDO = GetMutableDefault<UMovieSceneDoodleBinding>();
	if (!ensure(CustomBindingCDO))
	{
		return;
	}

	Sequencer::FCreateBindingParams Params;
	Params.bAllowCustomBinding = true;
	Params.CustomBinding = CustomBindingCDO->CreateNewCustomBinding(nullptr, *MovieScene);
	Params.bSetupDefaults = false; // Don't set up defaults (e.g. transform track) as it doesn't make sense here.

	FScopedTransaction Transaction(LOCTEXT("AddDoodle", "Add Doodle Scene"));

	const FGuid BindingGuid = FSequencerUtilities::CreateOrReplaceBinding(Sequencer.ToSharedRef(), /*Object*/nullptr, Params);
	if (!BindingGuid.IsValid())
	{
		Transaction.Cancel();
		return;
	}

	UMovieSceneFloatTrack* const Track = NewObject<UMovieSceneFloatTrack>(MovieScene, NAME_None, RF_Transactional);

	const FName OpacityPropertyName = UDoodleSceneObject::GetGlobalOpacityPropertyName();
	Track->SetPropertyNameAndPath(OpacityPropertyName, OpacityPropertyName.ToString());

	UMovieSceneFloatSection* const Section = CastChecked<UMovieSceneFloatSection>(Track->CreateNewSection());
	constexpr double EaseTime = 0.125;
	const int32 EaseDuration = MovieScene->GetTickResolution().AsFrameNumber(EaseTime).Value;
	const int32 SectionDuration = 1 + 2 * EaseDuration;
	const FFrameNumber PlayheadTime = Sequencer->GetLocalTime().ConvertTo(MovieScene->GetTickResolution()).FloorToFrame();
	const FFrameNumber SectionStartTime = PlayheadTime - FFrameNumber(SectionDuration / 2);

	Section->GetChannel().SetDefault(1.f);
	Section->EvalOptions.EnableAndSetCompletionMode(EMovieSceneCompletionMode::RestoreState);
	Section->InitialPlacementOnRow(Track->GetAllSections(), SectionStartTime, SectionDuration, /*InRowIndex*/0);
	Section->Easing.bManualEaseIn = true;
	Section->Easing.ManualEaseInDuration = EaseDuration;
	Section->Easing.bManualEaseOut = true;
	Section->Easing.ManualEaseOutDuration = EaseDuration;

	Track->AddSection(*Section);

	if (!MovieScene->AddGivenTrack(Track, BindingGuid))
	{
		Transaction.Cancel();
		return;
	}

	Sequencer->OnAddTrack(Track, BindingGuid);
}

} // UE::Doodle

#undef LOCTEXT_NAMESPACE
