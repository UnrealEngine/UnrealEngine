// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MovieSceneTimeController.h"
#include "MovieSceneMusicalClock.h"
#include "MusicEnvironmentMetronome.h"

namespace MovieSceneMusicalMode
{
	/**
	 * 
	 */
	struct FMetronomeTimeController : FMovieSceneTimeController_PlatformClock
	{
	public:
		FMetronomeTimeController(const TScriptInterface<IMusicEnvironmentMetronome>& Metronome, const UMovieSceneMusicalClock* Clock)
			: MetronomeObjectPtr(TStrongObjectPtr<UObject>(Metronome.GetObject()))
			, MetronomeInterfacePtr(Metronome.GetInterface())
			, MusicalMovieSceneClock(Clock)
		{}

		~FMetronomeTimeController() override;
	
		virtual void OnStartPlaying(const FQualifiedFrameTime& InStartTime) override;
		virtual void OnTick(float DeltaSeconds, float InPlayRate) override;
		virtual void OnStopPlaying(const FQualifiedFrameTime& InStopTime) override;
		virtual FFrameTime OnRequestCurrentTime(const FQualifiedFrameTime& InCurrentTime, float InPlayRate) override;

	private:
		TStrongObjectPtr<UObject> MetronomeObjectPtr;
		IMusicEnvironmentMetronome* MetronomeInterfacePtr;
		TWeakObjectPtr<const UMovieSceneMusicalClock> MusicalMovieSceneClock;
	};

	struct FSimpleSilentMusicalTimeController : FMovieSceneTimeController_PlatformClock
	{
		FSimpleSilentMusicalTimeController(float InAuthoredTempo, float InCurrentTempo)
			: AuthoredTempo(InAuthoredTempo)
			, CurrentTempo(InCurrentTempo)
			, LastRealWallClockTime(0.0)
			, RealWallClockTimeOfLastTempoChange(0.0)
			, ReportedTimeAtLastTempoChange(0.0)
			, ElapsedTimeAtTempo(0.0)
			, LastReportedTime(0.0)
		{}

		virtual FFrameTime OnRequestCurrentTime(const FQualifiedFrameTime& InCurrentTime, float InPlayRate) override;

		virtual void OnStartPlaying(const FQualifiedFrameTime& InStartTime) override;

		void OnSetAuditionTempo(float Tempo);
	
	private:
		float AuthoredTempo;
		float CurrentTempo;
		double LastRealWallClockTime;
		double RealWallClockTimeOfLastTempoChange;
		double ReportedTimeAtLastTempoChange;
		double ElapsedTimeAtTempo;
		double LastReportedTime;
	};
}