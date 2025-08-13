// Copyright Epic Games, Inc. All Rights Reserved.

#include "FrameHitchDecorationRecorder.h"

#include "Engine/TimecodeProvider.h"
#include "Hitching/FrameHitchSceneDecoration.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#include "Recorder/TakeRecorder.h"
#include "TakeRecorderSources.h"

#define LOCTEXT_NAMESPACE "FTimecodeTrackRecording"

namespace UE::TakeRecorder
{
namespace Private
{
/** Recurse all sections and get the maximum range used. */
static void CombineRange(TOptional<TRange<FFrameNumber>>& InOutRange, TConstArrayView<UMovieSceneTrack*> Tracks)
{
	for (UMovieSceneTrack* Track : Tracks)
	{
		for (UMovieSceneSection* Section : Track->GetAllSections())
		{
			if (Section->HasStartFrame() && Section->HasEndFrame())
			{
				if (!InOutRange.IsSet())
				{
					InOutRange = Section->GetRange();
				}
				else
				{
					InOutRange = TRange<FFrameNumber>::Hull(InOutRange.GetValue(), Section->GetRange());
				}
			}
		}
	}
}

/** Recurse sections and get the maximum range used. */
static TOptional<TRange<FFrameNumber>> GetGlobalFrameRange(const UMovieScene* MovieScene)
{
	TOptional<TRange<FFrameNumber>> FrameRange;

	CombineRange(FrameRange, MovieScene->GetTracks());
	for (const FMovieSceneBinding& Binding : MovieScene->GetBindings())
	{
		CombineRange(FrameRange, Binding.GetTracks());
	}

	return FrameRange;
}
}
FFrameHitchDecorationRecorder::FFrameHitchDecorationRecorder(TNotNull<UTimecodeProvider*> InRecordedProvider, TNotNull<UTakeRecorder*> InTakeRecorder)
	: WeakTimecodeProvider(InRecordedProvider)
	, WeakTakeRecorder(InTakeRecorder)
{
	InTakeRecorder->OnTickRecording().AddRaw(this, &FFrameHitchDecorationRecorder::OnTickRecording);
	InTakeRecorder->OnRecordingStopped().AddRaw(this, &FFrameHitchDecorationRecorder::OnRecordingStopped);
}

FFrameHitchDecorationRecorder::~FFrameHitchDecorationRecorder()
{
	if (UTakeRecorder* TakeRecorder = WeakTakeRecorder.Get())
	{
		TakeRecorder->OnTickRecording().RemoveAll(this);
		TakeRecorder->OnRecordingStopped().RemoveAll(this);
	}
}

void FFrameHitchDecorationRecorder::OnTickRecording(UTakeRecorder* InTakeRecorder, const FQualifiedFrameTime& InCurrentFrameTime)
{
	if (UTimecodeProvider* TimecodeProvider = WeakTimecodeProvider.Get())
	{
		const FQualifiedFrameTime RealTimeCode = TimecodeProvider->GetQualifiedFrameTime();
		TargetTimecodeValues.Emplace(InCurrentFrameTime, RealTimeCode);
	}
}

void FFrameHitchDecorationRecorder::OnRecordingStopped(UTakeRecorder* TakeRecorder) const
{
	using namespace TakesCore;
	ULevelSequence* RootSequence = TakeRecorder->GetSequence();
	UMovieScene* MovieScene = RootSequence->GetMovieScene();

	const TOptional<TRange<FFrameNumber>> GlobalFrameRange = Private::GetGlobalFrameRange(MovieScene);
	if (!GlobalFrameRange)
	{
		return;
	}
	
	UFrameHitchSceneDecoration* Decoration = MovieScene->GetOrCreateDecoration<UFrameHitchSceneDecoration>();
	const ETimecodeExtractionFlags Flags = ETimecodeExtractionFlags::Hours | ETimecodeExtractionFlags::Minutes
		| ETimecodeExtractionFlags::Seconds | ETimecodeExtractionFlags::Frames | ETimecodeExtractionFlags::Times;
	
	FTimecodeExtractionData TargetData = ExtractIntoTimecodeArrays(MovieScene, *GlobalFrameRange, TargetTimecodeValues, Flags);
	FTimecodeExtractionData ActualData = ExtractIntoTimecodeArrays(MovieScene, *GlobalFrameRange, UTakeRecorderSources::RecordedTimes, Flags);
	ensureMsgf(TargetData.Times.Num() == ActualData.Times.Num(),
		TEXT("Number of frames tagged with target timecode is %d but frames with actual timecode is %d. Investigate why they don't coincide."),
		TargetData.Times.Num(), ActualData.Times.Num()
		);
	ensure(TargetData.TCRate == ActualData.TCRate);
	
	Decoration->TargetTimecode.Set(
		MoveTemp(TargetData.Times), MoveTemp(TargetData.Hours), MoveTemp(TargetData.Minutes), MoveTemp(TargetData.Seconds), MoveTemp(TargetData.Frames)
		);
	Decoration->ActualTimecode.Set(
		MoveTemp(ActualData.Times), MoveTemp(ActualData.Hours), MoveTemp(ActualData.Minutes), MoveTemp(ActualData.Seconds), MoveTemp(ActualData.Frames)
		);
	Decoration->FrameRate = TargetData.TCRate; 
}
}

#undef LOCTEXT_NAMESPACE