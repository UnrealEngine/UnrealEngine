// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneMusicalClock.h"

#include "Engine/World.h"
#include "FrameBasedMusicMap.h"
#include "MovieScene.h"
#include "MovieSceneMusicTimeTransform.h"
#include "MetronomeTimeControllers.h"
#include "Sections/MovieSceneSectionTimingParameters.h"
#include "Sections/MovieSceneSubSection.h"
#include "MusicEnvironmentSubsystem.h"

TSharedPtr<FMovieSceneTimeController> UMovieSceneMusicalClock::MakeTimeController(UObject* PlaybackContext) const
{
	UWorld* ContextWorld = PlaybackContext ? PlaybackContext->GetWorld() : nullptr;

	if (ContextWorld && ( ContextWorld->WorldType == EWorldType::PIE || ContextWorld->WorldType == EWorldType::Game) )
	{
#if 0
		UMusicClockComponent* ClockComponent = Cast<UMusicClockComponent>(ClockComponentPath.ResolveObject());
		if (ClockComponent)
		{
			struct FMusicalTimeClock : FMovieSceneTimeController
			{
				TWeakObjectPtr<UMusicClockComponent> WeakClockComponent;
				TWeakObjectPtr<UFrameBasedMusicMap> WeakMusicMap;

				FMusicalTimeClock(UMusicClockComponent* ClockComponent, UFrameBasedMusicMap* Map)
					: WeakClockComponent(ClockComponent)
					, WeakMusicMap(Map)
				{}

				FFrameTime OnRequestCurrentTime(const FQualifiedFrameTime& InCurrentTime, float InPlayRate) override
				{
					UMusicClockComponent* ClockComponent = WeakClockComponent.Get();
					if (ClockComponent)
					{
						FMusicalTime MusicalTime = ClockComponent->OnRequestCurrentMusicalTime(InCurrentTime, InPlayRate);
						FFrameTime FrameTime = WeakMusicMap.Get()->GetFrameTime(MusicalTime);
						return NewTime = FFrameRate::TransformTime(FrameTime, WeakMusicMap.Get(), GetDisplayRate());
					}

					return FFrameTime();
				}

			};
			// Cast it to some kind of musical clock interface????
			return MakeShared<FMusicalTimeClock>(ClockComponent);
		}
#endif
	}

	if (TScriptInterface<IMusicEnvironmentMetronome> Metronome = UMusicEnvironmentSubsystem::Get().SpawnMetronome(PlaybackContext))
	{
		// Great... We have a nice metronome that will presumably beep along at the audition tempo.
		Metronome->Initialize(this->GetWorld());
		Metronome->SetMusicMap(MusicMap);
		return MakeShared<MovieSceneMusicalMode::FMetronomeTimeController>(Metronome, this);
	}
		
	// If we got here we couldn't spawn an audible metronome with the Music Environment Subsystem, so we will
	// create a simple time controller that will at least respond to audition tempo settings. It won't beep
	// or anything, but it is better than nothing.  
	return MakeShared<MovieSceneMusicalMode::FSimpleSilentMusicalTimeController>(MusicMap->GetInitialTempo(), 120.0f);
}

void UMovieSceneMusicalClock::HandleTickResolutionChange(FFrameRate PreviousTickResolution, FFrameRate NewTickResolution)
{
	if (MusicMap)
	{
		MusicMap->SetFrameResolution(NewTickResolution);
	}
}

bool UMovieSceneMusicalClock::MakeSubSequenceTransform(const FMovieSceneSectionTimingParametersFrames& Timing, const UMovieSceneSubSection* SubSection, FMovieSceneSequenceTransform& OutTransform) const
{
	UMovieScene* OuterMovieScene = SubSection->GetTypedOuter<UMovieScene>();
	UMovieScene* InnerMovieScene = GetTypedOuter<UMovieScene>();

	TRange<FFrameNumber> OuterRange = SubSection->GetRange();
	TRange<FFrameNumber> InnerRange = GetTypedOuter<UMovieScene>()->GetPlaybackRange();

	check(OuterRange.HasLowerBound());
	check(InnerRange.HasLowerBound() && InnerRange.HasUpperBound());
	check(OuterMovieScene);
	check(InnerMovieScene);

	UMovieSceneMusicalClock* OuterClock = OuterMovieScene->GetCustomClockAs<UMovieSceneMusicalClock>();
	UMovieSceneMusicalClock* InnerClock = OuterMovieScene->GetCustomClockAs<UMovieSceneMusicalClock>();
	if (!OuterClock || !InnerClock || !OuterClock->MusicMap || !InnerClock->MusicMap)
	{
		return false;
	}

	const UFrameBasedMusicMap* OuterMap = OuterClock->MusicMap;
	const UFrameBasedMusicMap* InnerMap = InnerClock->MusicMap;
	check(OuterMap);
	check(InnerMap);

	// ----------------------------------------------------------------------------
	// First things first, subtract the section start bound
	Timing.AddPositionInOuterAsOffset(OutTransform, -OuterRange.GetLowerBoundValue());

	// ----------------------------------------------------------------------------
	// FrameRate conversion
	if (InnerMovieScene->GetTickResolution() != OuterMovieScene->GetTickResolution())
	{
		Timing.AddFrameRateConversion(OutTransform, OuterMovieScene->GetTickResolution(), InnerMovieScene->GetTickResolution());
	}

	// ----------------------------------------------------------------------------
	// Musical transform
	UMovieSceneMusicTimeTransform* Mapper = NewObject<UMovieSceneMusicTimeTransform>(InnerMovieScene);
	Mapper->Initialize(OuterClock, InnerClock, OuterRange.GetLowerBoundValue());
	OutTransform.Add(0, FMovieSceneTimeWarpVariant(Mapper));

	// ----------------------------------------------------------------------------
	// Time warp
	Timing.AddPlayRate(OutTransform);


	// InnerStartOffset and InnerEndOffset are in frames that are both...
	// a. In units of the outer music map, and...
	// b. a count from the BEGINNING of the outer music map as a duration.
	// So we have some conversions to use...
	FMusicalTime StartOffsetAsMusicalTime = OuterMap->GetMusicalTime(Timing.InnerStartOffset);
	FFrameNumber RealInnerStartOffset = InnerMap->GetFrameTime(StartOffsetAsMusicalTime).RoundToFrame();
	FMusicalTime EndOffsetAsMusicalTime = OuterMap->GetMusicalTime(Timing.InnerEndOffset);
	FFrameNumber RealInnerEndOffset = InnerMap->GetFrameTime(EndOffsetAsMusicalTime).RoundToFrame();

	FMusicalTime LoopStartOffsetAsMusicalTime = OuterMap->GetMusicalTime(Timing.FirstLoopStartOffset);
	FFrameNumber RealFirstLoopStartOffset = InnerMap->GetFrameTime(LoopStartOffsetAsMusicalTime).RoundToFrame();


	FFrameNumber StartTime = InnerRange.GetLowerBoundValue() + RealInnerStartOffset;
	FFrameNumber EndTime = InnerRange.GetUpperBoundValue() - RealInnerEndOffset;
	FFrameNumber Duration = EndTime - StartTime;

	FFrameNumber LoopOffset(Timing.bLoop ? RealFirstLoopStartOffset : 0);

	FFrameNumber NegativeRateOffset = 0;
	if (Timing.PlayRate.GetType() == EMovieSceneTimeWarpType::FixedPlayRate && Timing.PlayRate.AsFixedPlayRate() < 0.0)
	{
		NegativeRateOffset = Duration;
	}

	// Start offset
	Timing.AddInnerStartOffset(OutTransform, StartTime + LoopOffset + NegativeRateOffset);

	// ----------------------------------------------------------------------------
	// Looping or clamping
	if (Duration > 0)
	{
		Timing.AddLoopingOrClampingAndReverse(OutTransform, Duration, -StartTime);
	}

	return true;
}

void UMovieSceneMusicalClock::CreateSimpleMusicMap(float InBpm, const FFrameBasedTimeSignature& InTimeSignature)
{
	MusicMap = NewObject<UFrameBasedMusicMap>(this, NAME_None, RF_Transactional);
	MusicMap->SetFrameResolution(this->GetTypedOuter<UMovieScene>()->GetTickResolution());
	MusicMap->Init(120.0f, { 4, 4 });
}
