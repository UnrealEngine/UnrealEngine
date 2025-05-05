// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaStreamEditorSequencerLibrary.h"

#include "IMediaStreamPlayer.h"
#include "LevelSequence.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "MediaStream.h"
#include "MovieScene.h"
#include "MovieSceneCommonHelpers.h"
#include "MovieSceneMediaSection.h"
#include "MovieSceneMediaTrack.h"

#define LOCTEXT_NAMESPACE "MediaStreamEditorSequencerLibrary"

ULevelSequence* FMediaStreamEditorSequencerLibrary::GetLevelSequence()
{
	if (ULevelSequence* FocusedSequence = ULevelSequenceEditorBlueprintLibrary::GetFocusedLevelSequence())
	{
		return FocusedSequence;
	}

	if (ULevelSequence* FocusedSequence = ULevelSequenceEditorBlueprintLibrary::GetCurrentLevelSequence())
	{
		return FocusedSequence;
	}

	return nullptr;
}

bool FMediaStreamEditorSequencerLibrary::HasTrack(UMediaStream* InMediaStream)
{
	if (!InMediaStream)
	{
		return false;
	}

	ULevelSequence* LevelSequence = GetLevelSequence();

	if (!LevelSequence)
	{
		return false;
	}

	UMovieScene* MovieScene = LevelSequence->GetMovieScene();

	if (!MovieScene)
	{
		return false;
	}

	UWorld* World = LevelSequence->GetWorld();

	if (!World)
	{
		return false;
	}

	TSharedRef<const UE::MovieScene::FSharedPlaybackState> SharedPlaybackState = MovieSceneHelpers::CreateTransientSharedPlaybackState(World, LevelSequence);
	const FGuid MediaStreamId = LevelSequence->FindBindingFromObject(InMediaStream, SharedPlaybackState);

	if (MediaStreamId.IsValid())
	{
		return !!MovieScene->FindTrack<UMovieSceneMediaTrack>(MediaStreamId);
	}

	return false;
}

bool FMediaStreamEditorSequencerLibrary::CanAddTrack(UMediaStream* InMediaStream)
{
	if (!InMediaStream)
	{
		return false;
	}

	if (InMediaStream->IsIn(GetTransientPackage()))
	{
		return false;
	}

	UObject* MediaObject = InMediaStream->GetSource().Object;

	// Can't add a proxy stream to a track.
	if (!IsValid(MediaObject) || MediaObject->IsA<UMediaStream>())
	{
		return false;
	}

	IMediaStreamPlayer* MediaStreamPlayerIntf = InMediaStream->GetPlayer().GetInterface();

	if (!MediaStreamPlayerIntf || MediaStreamPlayerIntf->IsReadOnly())
	{
		return false;
	}

	UMediaPlayer* MediaPlayer = MediaStreamPlayerIntf->GetPlayer();

	if (!MediaPlayer)
	{
		return false;
	}

	ULevelSequence* LevelSequence = GetLevelSequence();

	if (!LevelSequence)
	{
		return false;
	}

	UMovieScene* MovieScene = LevelSequence->GetMovieScene();

	if (!MovieScene)
	{
		return false;
	}

	UWorld* World = LevelSequence->GetWorld();

	if (!World)
	{
		return false;
	}

	TSharedRef<const UE::MovieScene::FSharedPlaybackState> SharedPlaybackState = MovieSceneHelpers::CreateTransientSharedPlaybackState(World, LevelSequence);
	const FGuid MediaStreamId = LevelSequence->FindBindingFromObject(InMediaStream, SharedPlaybackState);

	if (MediaStreamId.IsValid())
	{
		return !MovieScene->FindTrack<UMovieSceneMediaTrack>(MediaStreamId);
	}

	return LevelSequence->CanPossessObject(*InMediaStream, World);
}

void FMediaStreamEditorSequencerLibrary::AddTrack(UMediaStream* InMediaStream)
{
	if (!InMediaStream || !CanAddTrack(InMediaStream))
	{
		return;
	}

	IMediaStreamPlayer* MediaStreamPlayerIntf = InMediaStream->GetPlayer().GetInterface();

	if (!MediaStreamPlayerIntf || MediaStreamPlayerIntf->IsReadOnly())
	{
		return;
	}

	UMediaPlayer* MediaPlayer = MediaStreamPlayerIntf->GetPlayer();

	if (!MediaPlayer)
	{
		return;
	}

	ULevelSequence* LevelSequence = GetLevelSequence();

	if (!LevelSequence)
	{
		return;
	}

	UMovieScene* MovieScene = LevelSequence->GetMovieScene();

	if (!MovieScene)
	{
		return;
	}

	UWorld* World = LevelSequence->GetWorld();

	if (!World)
	{
		return;
	}

	TSharedRef<const UE::MovieScene::FSharedPlaybackState> SharedPlaybackState = MovieSceneHelpers::CreateTransientSharedPlaybackState(World, LevelSequence);
	FGuid MediaStreamId = LevelSequence->FindBindingFromObject(InMediaStream, SharedPlaybackState);

	const FString MediaPlayerPath = MediaPlayer->GetPathName();

	if (!MediaStreamId.IsValid())
	{
		const FString DefaultBindingName = TEXT("MediaStream");
		const FMovieScenePossessable Possessable(DefaultBindingName, UMediaStream::StaticClass());
		const FMovieSceneBinding Binding(Possessable.GetGuid(), DefaultBindingName);
		MovieScene->AddPossessable(Possessable, Binding);
		MediaStreamId = Possessable.GetGuid();
		LevelSequence->BindPossessableObject(MediaStreamId, *InMediaStream, World);

		if (!MediaStreamId.IsValid())
		{
			return;
		}
	}

	if (MovieScene->FindTrack<UMovieSceneMediaTrack>(MediaStreamId))
	{
		return;
	}

	UMovieSceneMediaTrack* MediaTrack = MovieScene->AddTrack<UMovieSceneMediaTrack>(MediaStreamId);

	if (!MediaTrack)
	{
		return;
	}

	TRange<FFrameNumber> Range = MovieScene->GetPlaybackRange();

	if (Range.GetLowerBound().IsOpen())
	{
		Range.SetLowerBound(FFrameNumber(0));
	}

	if (Range.GetUpperBound().IsOpen() || Range.GetUpperBound().GetValue() == 0)
	{
		Range.SetUpperBound(FFrameNumber(250));
	}

	UMovieSceneMediaSection* MediaSection = Cast<UMovieSceneMediaSection>(MediaTrack->CreateNewSection());
	MediaSection->bUseExternalMediaPlayer = true;
	MediaSection->ExternalMediaPlayer = MediaPlayer;
	MediaSection->SetStartFrame(Range.GetLowerBound());
	MediaSection->SetEndFrame(Range.GetUpperBound());
	MediaSection->SetMediaSourceProxy(UE::MovieScene::FRelativeObjectBindingID(MediaStreamId), /* Proxy Index */ 0);

	MediaTrack->SetDisplayName(LOCTEXT("MediaTrack", "Media Track"));

	MediaTrack->AddSection(*MediaSection);
}

#undef LOCTEXT_NAMESPACE
