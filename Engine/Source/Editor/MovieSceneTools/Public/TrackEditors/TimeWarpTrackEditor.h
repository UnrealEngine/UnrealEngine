// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "KeyframeTrackEditor.h"
#include "Tracks/MovieSceneTimeWarpTrack.h"
#include "MVVM/ViewModels/TrackModel.h"
#include "MVVM/Extensions/DynamicExtensionContainer.h"
#include "MVVM/Extensions/ITimeDomainExtension.h"

namespace UE::Sequencer { struct FAddKeyResult; }

#include "MVVM/ViewModels/TimeWarpTrackModel.h"

class UMovieSceneTimeWarpGetter;

template <typename T> class TSubclassOf;

class FTimeWarpTrackEditor
	: public FKeyframeTrackEditor<UMovieSceneTimeWarpTrack>
{
public:

	FTimeWarpTrackEditor(TSharedRef<ISequencer> InSequencer)
		: FKeyframeTrackEditor<UMovieSceneTimeWarpTrack>(InSequencer)
	{}

	static TSharedRef<ISequencerTrackEditor> CreateTrackEditor(TSharedRef<ISequencer> InSequencer)
	{
		return MakeShared<FTimeWarpTrackEditor>(InSequencer);
	}

	static TSharedPtr<UE::Sequencer::FTrackModel> CreateTrackModel(UMovieSceneTrack* Track);

	MOVIESCENETOOLS_API void HandleAddTimeWarpTrack(TSubclassOf<UMovieSceneTimeWarpGetter> ClassType);

private:
	virtual FText GetDisplayName() const override;
	virtual void BuildPinnedAddTrackMenu(FMenuBuilder& MenuBuilder) override;
	virtual void ProcessKeyOperation(FFrameNumber InKeyTime, const UE::Sequencer::FKeyOperation& Operation, ISequencer& InSequencer, TArray<UE::Sequencer::FAddKeyResult>* OutResults = nullptr) override;
	virtual TSharedRef<ISequencerSection> MakeSectionInterface(UMovieSceneSection& SectionObject, UMovieSceneTrack& Track, FGuid ObjectBinding) override;
	virtual bool SupportsSequence(UMovieSceneSequence* InSequence) const override;
};
