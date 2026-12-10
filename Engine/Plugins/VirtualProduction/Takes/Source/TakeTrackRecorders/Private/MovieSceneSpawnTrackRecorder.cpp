// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TrackRecorders/MovieSceneSpawnTrackRecorder.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "KeyParams.h"
#include "MovieScene.h"
#include "Sections/MovieSceneBoolSection.h"
#include "Tracks/MovieSceneSpawnTrack.h"
#include "Channels/MovieSceneBoolChannel.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "MovieSceneSequence.h"
#include "MovieSceneSpawnableAnnotation.h"
#include "TrackRecorders/IMovieSceneTrackRecorderHost.h"
#include "Trace/TakeTrackRecordersTracing.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneSpawnTrackRecorder)

DEFINE_LOG_CATEGORY(SpawnSerialization);

namespace UE::MovieSceneSpawnTrackRecorder::Private
{

/**
 * Tri-state override for forcing despawning on pause and respawning on resume.
 * 0  - Follow the setting in the take recorder settings (default). Negative values are treated as 0.
 * 1  - Force not despawning and respawning on pause/resume.
 * 2+ - Force despawning and respawning on pause/resume.
 */
static int32 OverrideDespawnOnPause = 0;

static FAutoConsoleVariableRef CVarOverrideDespawnOnPause(
	TEXT("TakeRecorder.OverrideDespawnOnPause"),
	OverrideDespawnOnPause,
	TEXT("Tri-state override for forcing despawning on pause and respawning on resume.\n")
	TEXT("0  - Follow the setting in the take recorder settings (default). Negative values are treated as 0.\n")
	TEXT("1  - Force not despawning and respawning on pause/resume.\n")
	TEXT("2+ - Force despawning and respawning on pause/resume."),
	ECVF_Default);

} // namespace UE::MovieSceneSpawnTrackRecorder::Private

UMovieSceneTrackRecorder* FMovieSceneSpawnTrackRecorderFactory::CreateTrackRecorderForObject() const
{
	return NewObject<UMovieSceneSpawnTrackRecorder>();
}

bool FMovieSceneSpawnTrackRecorderFactory::CanRecordObject(UObject* InObjectToRecord) const
{
	return InObjectToRecord->IsA<AActor>();
}

void UMovieSceneSpawnTrackRecorder::CreateTrackImpl()
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieSceneSpawnTrackRecorder::CreateTrackImpl);
	UMovieSceneSequence* Sequence = MovieScene->GetTypedOuter<UMovieSceneSequence>();
	if (!Sequence)
	{
		return;
	}
	if (!MovieSceneHelpers::IsBoundToAnySpawnable(Sequence, ObjectGuid, MovieSceneHelpers::CreateTransientSharedPlaybackState(this, Sequence)))
	{
		return;
	}

	UMovieSceneSpawnTrack* SpawnTrack = MovieScene->FindTrack<UMovieSceneSpawnTrack>(ObjectGuid);
	if (!SpawnTrack)
	{
		SpawnTrack = MovieScene->AddTrack<UMovieSceneSpawnTrack>(ObjectGuid);
	}
	else if (!SpawnTrack->GetAllSections().IsEmpty())
	{
		// For Sequencer-managed actors, existing sections are inherited
		// from the source sequence (CleanExistingDataFromSequence was intentionally skipped for them).
		// Removing them would cause Sequencer to destroy the spawnable on the next evaluation tick,
		// so preserve them and skip adding a new section.
		// For normal actors, fall through to RemoveAllAnimationData() and add a fresh section.
		if (TOptional<FMovieSceneSpawnableAnnotation> SpawnableAnnotation = FMovieSceneSpawnableAnnotation::Find(ObjectToRecord.Get()))
		{
			return;
		}
		SpawnTrack->RemoveAllAnimationData();
	}

	if (SpawnTrack)
	{
		MovieSceneSection = Cast<UMovieSceneBoolSection>(SpawnTrack->CreateNewSection());
		SpawnTrack->UMovieSceneTrack::AddSection(*MovieSceneSection);
		SpawnTrack->SetObjectId(ObjectGuid);

		FMovieSceneBoolChannel* BoolChannel = MovieSceneSection->GetChannelProxy().GetChannel<FMovieSceneBoolChannel>(0);
		check(BoolChannel);
		bSetFirstKey = true;
		bWasSpawned = ObjectToRecord.IsValid();
		bHasSpawnKey = false;
		LastChannelSpawnState.Reset();
		UnkeyedSpawnChanges.Reset();
		BoolChannel->SetDefault(bWasSpawned);
		FText Error;
		FString Name = ObjectToRecord.IsValid() ? ObjectToRecord->GetName() : MovieSceneSection->GetName();
		FName SerializedType("Spawn");
		FString FileName = FString::Printf(TEXT("%s_%s"), *(SerializedType.ToString()), *Name);

		FFrameRate TickResolution = MovieScene->GetTickResolution();

		FSpawnFileHeader Header(TickResolution, SerializedType, ObjectGuid);
		if (!SpawnSerializer.OpenForWrite(FileName, Header, Error))
		{
			//UE_LOGF(LogFrameTransport, Error, "Cannot open frame debugger cache %ls. Failed to create archive.", *InFilename);
			UE_LOGF(SpawnSerialization, Warning, "Error Opening Spawn Sequencer File: Object '%ls' Error '%ls'", *(Name), *(Error.ToString()));
		}

	}
}

void UMovieSceneSpawnTrackRecorder::FinalizeTrackImpl()
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieSceneSpawnTrackRecorder::FinalizeTrackImpl);
	if (!MovieSceneSection.IsValid())
	{
		return;
	}

	// If the Track is degenerate, assume the actor was spawned and destroyed. Give it a 1 frame spawn Track.
	if (MovieSceneSection->GetRange().IsDegenerate() && MovieSceneSection->HasEndFrame())
	{
		FMovieSceneBoolChannel* Channel = MovieSceneSection->GetChannelProxy().GetChannel<FMovieSceneBoolChannel>(0);
		if (ensure(Channel))
		{
			FFrameTime OneFrame = FFrameRate::TransformTime(FFrameTime(1), FFrameRate(1, 1), MovieSceneSection->GetTypedOuter<UMovieScene>()->GetTickResolution());

			FFrameRate   TickResolution   = MovieSceneSection->GetTypedOuter<UMovieScene>()->GetTickResolution();
			FFrameNumber StartTime		  = MovieSceneSection->GetExclusiveEndFrame() - OneFrame.GetFrame();

			Channel->GetData().AddKey(StartTime, true);
			MovieSceneSection->SetStartFrame(StartTime);

			FSpawnProperty Property(StartTime, true);
			SpawnSerializer.WriteFrameData(SpawnSerializer.FramesWritten, Property);
		}
	}

	SpawnSerializer.Close();

}

void UMovieSceneSpawnTrackRecorder::RecordSampleImpl(const FQualifiedFrameTime& CurrentTime)
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieSceneSpawnTrackRecorder::RecordSampleImpl);
	if (!MovieSceneSection.IsValid())
	{
		return;
	}

	FFrameRate   TickResolution = MovieSceneSection->GetTypedOuter<UMovieScene>()->GetTickResolution();
	FFrameNumber FrameNumber = CurrentTime.ConvertTo(TickResolution).FloorToFrame();

	const bool bSpawned = ObjectToRecord.IsValid();
	if (bSpawned)
	{
		// Expand our section to encompass the new frame so we can see it animating as you record.
		MovieSceneSection->SetEndFrame(FrameNumber);
	}

	// Only add a new key if the value has changed.
	if (bSpawned != bWasSpawned || bSetFirstKey)
	{
		bSetFirstKey = false;
		FSpawnProperty Property(FrameNumber, bSpawned);
		SpawnSerializer.WriteFrameData(SpawnSerializer.FramesWritten, Property);
		bWasSpawned = bSpawned;
	}

	if (!LastChannelSpawnState.IsSet() || LastChannelSpawnState.GetValue() != bSpawned)
	{
		AddChannelKey(FrameNumber, bSpawned);
	}
}

bool UMovieSceneSpawnTrackRecorder::LoadRecordedFile(const FString& FileName, UMovieScene *InMovieScene, TMap<FGuid, AActor*>& ActorGuidToActorMap, TFunction<void()> InCompletionCallback)
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieSceneSpawnTrackRecorder::LoadRecordedFile);
	bool bFileExists = SpawnSerializer.DoesFileExist(FileName);
	if (bFileExists)
	{
		FText Error;
		FSpawnFileHeader Header;

		if (SpawnSerializer.OpenForRead(FileName, Header, Error))
		{
			SpawnSerializer.GetDataRanges([this, InMovieScene, FileName, Header, InCompletionCallback](uint64 InMinFrameId, uint64 InMaxFrameId)
			{
				auto OnReadComplete = [this, InMovieScene, Header, InCompletionCallback]()
				{
					UMovieSceneSpawnTrack* SpawnTrack = InMovieScene->FindTrack<UMovieSceneSpawnTrack>(Header.Guid);
					if (!SpawnTrack)
					{
						SpawnTrack = InMovieScene->AddTrack<UMovieSceneSpawnTrack>(Header.Guid);
					}
					else
					{
						SpawnTrack->RemoveAllAnimationData();
					}

					if (SpawnTrack)
					{
						MovieSceneSection = Cast<UMovieSceneBoolSection>(SpawnTrack->CreateNewSection());

						SpawnTrack->UMovieSceneTrack::AddSection(*MovieSceneSection);
						SpawnTrack->SetObjectId(Header.Guid);

						FMovieSceneBoolChannel* BoolChannel = MovieSceneSection->GetChannelProxy().GetChannel<FMovieSceneBoolChannel>(0);
						check(BoolChannel);
						BoolChannel->SetDefault(false);

						TArray<FSpawnSerializedFrame> &InFrames = SpawnSerializer.ResultData;
						if (InFrames.Num() > 0)
						{
							FFrameRate InFrameRate = Header.TickResolution;
							for (const FSpawnSerializedFrame& SerializedFrame : InFrames)
							{
								const FSpawnProperty& Frame = SerializedFrame.Frame;

								FFrameRate   TickResolution = MovieSceneSection->GetTypedOuter<UMovieScene>()->GetTickResolution();
								FFrameTime FrameTime = FFrameRate::TransformTime(Frame.Time, InFrameRate, TickResolution);
								FFrameNumber CurrentFrame = FrameTime.FrameNumber;
								BoolChannel->GetData().AddKey(CurrentFrame, Frame.bVal);
								MovieSceneSection->ExpandToFrame(CurrentFrame);
							}
						}
					}
					SpawnSerializer.Close();
					InCompletionCallback();
				}; //callback

				SpawnSerializer.ReadFramesAtFrameRange(InMinFrameId, InMaxFrameId, OnReadComplete);

			});
			return true;
		}
		else
		{
			SpawnSerializer.Close();
		}
	}

	return false;
}

EMovieSceneTrackRecorderPauseResult UMovieSceneSpawnTrackRecorder::PauseRecordingImpl(const FTimecode& InPauseTimecode, const FFrameNumber& InPauseFrame)
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieSceneSpawnTrackRecorder::PauseRecordingImpl);
	if (ShouldDespawnOnPause())
	{
		AddSpawnKey(InPauseFrame, false);
	}
	return EMovieSceneTrackRecorderPauseResult::HeldSection;
}

void UMovieSceneSpawnTrackRecorder::ResumeRecordingImpl(const FTimecode& InResumeTimecode, const FFrameNumber& InResumeFrame)
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieSceneSpawnTrackRecorder::ResumeRecordingImpl);
	// Only add a resume key if one or more spawn keys have been added this take. The cvar and setting are deliberately not checked here, so a change
	// to either during a pause cannot leave the actor recorded as despawned.
	if (bHasSpawnKey)
	{
		AddSpawnKey(InResumeFrame, true);
	}
}

bool UMovieSceneSpawnTrackRecorder::HandleTargetReplacedOnResume(UObject* InNewObject)
{
	return ::IsValid(InNewObject) && InNewObject->IsA<AActor>();
}

bool UMovieSceneSpawnTrackRecorder::ShouldDespawnOnPause() const
{
	if (UE::MovieSceneSpawnTrackRecorder::Private::OverrideDespawnOnPause <= 0)
	{
		return OwningTakeRecorderSource->GetTrackRecorderSettings().bDespawnOnPause;
	}

	return UE::MovieSceneSpawnTrackRecorder::Private::OverrideDespawnOnPause >= 2;
}

void UMovieSceneSpawnTrackRecorder::AddSpawnKey(const FFrameNumber& InFrame, bool bInSpawnValue)
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieSceneSpawnTrackRecorder::AddSpawnKey);
	if (!MovieSceneSection.IsValid())
	{
		return;
	}

	if (!bHasSpawnKey)
	{
		bHasSpawnKey = true;

		// The pause keys only make sense against the spawn state the recording has seen so far, so key that in too.
		FMovieSceneBoolChannel* BoolChannel = MovieSceneSection->GetChannelProxy().GetChannel<FMovieSceneBoolChannel>(0);
		for (const FSpawnProperty& SpawnChange : UnkeyedSpawnChanges)
		{
			BoolChannel->GetData().UpdateOrAddKey(SpawnChange.Time, SpawnChange.bVal);
		}
		UnkeyedSpawnChanges.Empty();
	}

	const bool bSpawned = ObjectToRecord.IsValid();
	// Only a resume key needs the actor to be present. A pause key is always false, so it is still written for an actor that
	// has already gone, or a replacement found on resume would leave the channel spawned across the whole pause.
	if (bInSpawnValue && !bSpawned)
	{
		return;
	}

	if (bSetFirstKey)
	{
		bSetFirstKey = false;

		// Serialized spawn channels default to false when reloaded, so key the state the recording started with before forcing the
		// pause/resume value below. A pause on the start frame itself defines the start value.
		const FFrameNumber StartFrame = MovieSceneSection->GetInclusiveStartFrame();
		if (InFrame != StartFrame)
		{
			FSpawnProperty InitialProperty(StartFrame, bWasSpawned);
			SpawnSerializer.WriteFrameData(SpawnSerializer.FramesWritten, InitialProperty);
			AddChannelKey(StartFrame, bWasSpawned);
		}
	}

	if (!LastChannelSpawnState.IsSet() || LastChannelSpawnState.GetValue() != bInSpawnValue)
	{
		// Expand our section to encompass the new frame so we can see it animating as you record.
		MovieSceneSection->SetEndFrame(TRangeBound<FFrameNumber>::Inclusive(InFrame));

		FSpawnProperty Property(InFrame, bInSpawnValue);
		SpawnSerializer.WriteFrameData(SpawnSerializer.FramesWritten, Property);
		AddChannelKey(InFrame, bInSpawnValue);
	}

	bWasSpawned = bInSpawnValue;
}

void UMovieSceneSpawnTrackRecorder::AddChannelKey(const FFrameNumber& InFrame, bool bInSpawnValue)
{
	LastChannelSpawnState = bInSpawnValue;

	if (!bHasSpawnKey)
	{
		UnkeyedSpawnChanges.Emplace(InFrame, bInSpawnValue);
		return;
	}

	// Updating rather than adding keeps a pause or resume on the frame of a sampled change from leaving two conflicting keys.
	FMovieSceneBoolChannel* BoolChannel = MovieSceneSection->GetChannelProxy().GetChannel<FMovieSceneBoolChannel>(0);
	BoolChannel->GetData().UpdateOrAddKey(InFrame, bInSpawnValue);
}

