// Copyright Epic Games, Inc. All Rights Reserved.

#include "HarmonixMetasound/Components/MusicClockDriverBase.h"
#include "Engine/World.h"

void FMusicClockDriverBase::ResetDefaultSongMaps(float DefaultTempo, int32 DefaultTimeSigNum, int32 DefaultTimeSigDenom)
{
	DefaultMaps.EmptyAllMaps();
	DefaultMaps.Init(Harmonix::Midi::Constants::GTicksPerQuarterNoteInt);
	DefaultMaps.GetTempoMap().AddTempoInfoPoint(Harmonix::Midi::Constants::BPMToMidiTempo(DefaultTempo), 0);
	DefaultMaps.GetBarMap().AddTimeSignatureAtBarIncludingCountIn(0, DefaultTimeSigNum, DefaultTimeSigDenom);
}

FMusicClockDriverBase::FMusicClockDriverBase(UObject* WorldContextObject, const FMusicClockSettingsBase& Settings)
{
	ResetDefaultSongMaps(Settings.DefaultTempo, Settings.DefaultTimeSigNumerator, Settings.DefaultTimeSigDenominator);
	ContextObj = TWeakObjectPtr<UObject>(WorldContextObject);
}

FMusicClockDriverBase::~FMusicClockDriverBase()
{
}

double FMusicClockDriverBase::GetWallClockTime() const
{
	if (TStrongObjectPtr<UObject> Obj = ContextObj.Pin())
	{
		if (Obj->GetWorld())
		{
			return Obj->GetWorld()->GetRealTimeSeconds();
		}
	}

	if (GWorld)
	{
		return GWorld->GetRealTimeSeconds();
	}
	
	return 0.0;
}


const TOptional<FMidiSongPos>& FMusicClockDriverBase::TryGetCurrentSongPos(ECalibratedMusicTimebase Timebase) const
{
	return CurrentSongPos[GetArrayIndexForTimebase(Timebase)];
}

const TOptional<FMidiSongPos>& FMusicClockDriverBase::TryGetPreviousSongPos(ECalibratedMusicTimebase Timebase) const
{
	return PrevSongPos[GetArrayIndexForTimebase(Timebase)];
}

float FMusicClockDriverBase::GetDeltaBarF(ECalibratedMusicTimebase Timebase) const
{
	const TOptional<FMidiSongPos>& Current = TryGetCurrentSongPos(Timebase);
	const TOptional<FMidiSongPos>& Previous = TryGetPreviousSongPos(Timebase);
	// PrevSongPos holds still while paused, so only a running clock that has updated since resuming moves.
	return (GetState() == EMusicClockState::Running && !bResumedSinceUpdate && Current && Previous)
		? Current->BarsIncludingCountIn - Previous->BarsIncludingCountIn : 0.0f;
}

float FMusicClockDriverBase::GetDeltaBeatF(ECalibratedMusicTimebase Timebase) const
{
	const TOptional<FMidiSongPos>& Current = TryGetCurrentSongPos(Timebase);
	const TOptional<FMidiSongPos>& Previous = TryGetPreviousSongPos(Timebase);
	return (GetState() == EMusicClockState::Running && !bResumedSinceUpdate && Current && Previous)
		? Current->BeatsIncludingCountIn - Previous->BeatsIncludingCountIn : 0.0f;
}

void FMusicClockDriverBase::Start()
{
	OnStart();

	for (ECalibratedMusicTimebase Timebase : TEnumRange<ECalibratedMusicTimebase>())
	{
		CurrentSongPos[(int32)Timebase].Reset();
	}

	MusicClockState = EMusicClockState::Running;
}

void FMusicClockDriverBase::Continue()
{
	if (MusicClockState != EMusicClockState::Paused)
	{
		return;
	}
	
	OnContinue();
	bResumedSinceUpdate = true;
	MusicClockState = EMusicClockState::Running;
}

void FMusicClockDriverBase::Pause()
{
	if (MusicClockState != EMusicClockState::Running)
	{
		return;
	}

	OnPause();
	MusicClockState = EMusicClockState::Paused;
}

void FMusicClockDriverBase::Stop()
{
	OnStop();
	MusicClockState = EMusicClockState::Stopped;

	for (ECalibratedMusicTimebase Timebase : TEnumRange<ECalibratedMusicTimebase>())
	{
		CurrentSongPos[(int32)Timebase].Reset();
	}
}

float FMusicClockDriverBase::GetCurrentBeatsPerSecond(ECalibratedMusicTimebase Timebase) const
{
	const TOptional<FMidiSongPos>& Pos = TryGetCurrentSongPos(Timebase);
	return Pos ? Pos->GetBeatsPerSecond() * CurrentClockAdvanceRate : 0.0f;
}

float FMusicClockDriverBase::GetCurrentBarsPerSecond(ECalibratedMusicTimebase Timebase) const
{
	const TOptional<FMidiSongPos>& Pos = TryGetCurrentSongPos(Timebase);
	return Pos ? Pos->GetBarsPerSecond() * CurrentClockAdvanceRate : 0.0f;
}

void FMusicClockDriverBase::UpdateClockForGameFrame()
{
	//	Not for use outside the game thread.
	if (ensureMsgf(
		IsInGameThread(),
		TEXT("%hs called from non-game thread.  This is not supported!"), __FUNCTION__) == false)
	{
		return;
	}

	if (GFrameCounter == LastUpdateFrame)
	{
		return;
	}

	//	Run the actual clock update.
	if (GetState() == EMusicClockState::Running)
	{
		for (ECalibratedMusicTimebase Timebase : TEnumRange<ECalibratedMusicTimebase>())
		{
			PrevSongPos[(int32)Timebase] = CurrentSongPos[(int32)Timebase];
		}
		bResumedSinceUpdate = false;

		if (RefreshCurrentSongPos())
		{
			LastUpdateFrame = GFrameCounter;
		}
	}
}

int32 FMusicClockDriverBase::GetArrayIndexForTimebase(ECalibratedMusicTimebase Timebase) const
{
	int32 TimebaseIndex = (int32)Timebase;
	if (!ensure(TimebaseIndex >= 0 && TimebaseIndex < (int32)ECalibratedMusicTimebase::Count))
	{
		// minor robustness, return something even if there's an illegal value.
		return (int32)ECalibratedMusicTimebase::VideoRenderTime;
	}

	return TimebaseIndex;
}

void FMusicClockDriverBase::SetCurrentSongPos(ECalibratedMusicTimebase Timebase, const TOptional<FMidiSongPos>& InSongPos)
{
	CurrentSongPos[GetArrayIndexForTimebase(Timebase)] = InSongPos;
}

void FMusicClockDriverBase::SetCurrentSongPosByTime(ECalibratedMusicTimebase Timebase, float InElapsedMs)
{
	TOptional<FMidiSongPos>& SongPos = CurrentSongPos[GetArrayIndexForTimebase(Timebase)];
	if (!SongPos)
	{
		SongPos.Emplace();
	}
	SongPos->SetByTime(InElapsedMs, GetCurrentSongMapEvaluator());
}

void FMusicClockDriverBase::SetCurrentSongPosByTick(ECalibratedMusicTimebase Timebase, float InTick)
{
	TOptional<FMidiSongPos>& SongPos = CurrentSongPos[GetArrayIndexForTimebase(Timebase)];
	if (!SongPos)
	{
		SongPos.Emplace();
	}
	SongPos->SetByTick(InTick, GetCurrentSongMapEvaluator());
}
