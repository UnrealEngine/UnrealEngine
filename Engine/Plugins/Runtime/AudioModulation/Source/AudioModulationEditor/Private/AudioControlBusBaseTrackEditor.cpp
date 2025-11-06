// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioControlBusBaseTrackEditor.h"

#include "AssetRegistry/AssetData.h"

FAudioControlBusBaseTrackEditor::FAudioControlBusBaseTrackEditor(TSharedRef<ISequencer> InSequencer)
	: FMovieSceneTrackEditor(InSequencer)
{
}

FAudioControlBusBaseTrackEditor::~FAudioControlBusBaseTrackEditor()
{
}

bool FAudioControlBusBaseTrackEditor::SupportsSequence(UMovieSceneSequence* InSequence) const
{
	return true;
}

bool FAudioControlBusBaseTrackEditor::IsResizable(UMovieSceneTrack* InTrack) const
{
	return false;
}

void FAudioControlBusBaseTrackEditor::AddControlBusAssetTrackToSequence(const FAssetData& InAssetData)
{
}

void FAudioControlBusBaseTrackEditor::OnAudioControlBusAssetEnterPressed(const TArray<FAssetData>& AssetData)
{
	// By default enter will select the first list element if there is at least 1 element
	if (AssetData.Num() > 0)
	{
		AddControlBusAssetTrackToSequence(AssetData[0]);
	}
}
