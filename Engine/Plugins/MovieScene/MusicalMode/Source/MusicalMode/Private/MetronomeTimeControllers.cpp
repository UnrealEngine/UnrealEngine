// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetronomeTimeControllers.h"
#include "MovieSceneMusicalClock.h"
#include "Misc/MusicalTime.h"

namespace MovieSceneMusicalMode
{
	FMetronomeTimeController::~FMetronomeTimeController()
	{
		// It may take a while before the UObject we are referencing actually gets GC'd, so
		// be sure it isn't still playing a metronome sound while it waits...
		if (MetronomeInterfacePtr)
		{
			MetronomeInterfacePtr->Stop();
		}
		MetronomeInterfacePtr = nullptr;
		MetronomeObjectPtr = nullptr;
	}

	void FMetronomeTimeController::OnStartPlaying(const FQualifiedFrameTime& InStartTime)
	{
		check(MetronomeInterfacePtr);
		if (TStrongObjectPtr<const UMovieSceneMusicalClock> Clock = MusicalMovieSceneClock.Pin())
		{
			float FromSeconds = static_cast<float>(InStartTime.AsSeconds() * Clock->MusicMap->GetInitialTempo() / MetronomeInterfacePtr->GetCurrentTempo());
			MetronomeInterfacePtr->Start(FromSeconds);
		}
		else
		{
			MetronomeInterfacePtr->Start(InStartTime.AsSeconds());
		}
	}

	void FMetronomeTimeController::OnTick(float DeltaSeconds, float InPlayRate)
	{
		check(MetronomeInterfacePtr);
		MetronomeInterfacePtr->Tick(DeltaSeconds);
	}

	void FMetronomeTimeController::OnStopPlaying(const FQualifiedFrameTime& InStopTime)
	{
		check(MetronomeInterfacePtr);
		MetronomeInterfacePtr->Stop();
	}

	FFrameTime FMetronomeTimeController::OnRequestCurrentTime(const FQualifiedFrameTime& InCurrentTime, float InPlayRate)
	{
		check(MetronomeInterfacePtr);
		if (TStrongObjectPtr<const UMovieSceneMusicalClock> Clock = MusicalMovieSceneClock.Pin())
		{
			MetronomeInterfacePtr->SetTempo(Clock->GetAuditionTempo());
			FMusicalTime MetronomePosition = MetronomeInterfacePtr->GetMusicalTime();
			FFrameTime MovieResFrameTime = Clock->MusicMap->GetFrameTime(MetronomePosition);
			FFrameTime ConvertedTime = ConvertFrameTime(MovieResFrameTime, Clock->MusicMap->FrameResolution, InCurrentTime.Rate);  
			return ConvertedTime;
		}
		return FFrameTime();
	}

	FFrameTime FSimpleSilentMusicalTimeController::OnRequestCurrentTime(const FQualifiedFrameTime& InCurrentTime, float InPlayRate)
	{
		LastRealWallClockTime = FMovieSceneTimeController_PlatformClock::OnRequestCurrentTime(InCurrentTime, InPlayRate).AsDecimal();
		double DeltaTimeAtCurrentTempo = LastRealWallClockTime - RealWallClockTimeOfLastTempoChange;
		double TimeScale = (CurrentTempo / AuthoredTempo);
		ElapsedTimeAtTempo = DeltaTimeAtCurrentTempo * TimeScale;
		LastReportedTime = ReportedTimeAtLastTempoChange + ElapsedTimeAtTempo;
		return FFrameTime::FromDecimal(LastReportedTime);
	}

	void FSimpleSilentMusicalTimeController::OnSetAuditionTempo(float Tempo)
	{
		CurrentTempo = Tempo;
		RealWallClockTimeOfLastTempoChange = LastRealWallClockTime;
		ReportedTimeAtLastTempoChange = LastReportedTime;
		ElapsedTimeAtTempo = 0.0;
	}

	void FSimpleSilentMusicalTimeController::OnStartPlaying(const FQualifiedFrameTime& InStartTime)
	{
		FMovieSceneTimeController_PlatformClock::OnStartPlaying(InStartTime);
		LastRealWallClockTime = FMovieSceneTimeController_PlatformClock::OnRequestCurrentTime(InStartTime, 1.0f).AsDecimal();
		RealWallClockTimeOfLastTempoChange = LastRealWallClockTime;
		ReportedTimeAtLastTempoChange = LastRealWallClockTime;
		LastReportedTime = LastRealWallClockTime;
		ElapsedTimeAtTempo = 0.0;
	}
}