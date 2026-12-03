// Copyright Epic Games, Inc. All Rights Reserved.

#include "HarmonixMetasound/MusicClock/MusicClock.h"
#include "HarmonixMetasound/MusicSource/MetasoundMusicSource.h"
#include "HarmonixMetasound/Subsystems/MidiClockUpdateSubsystem.h"
#include "HarmonixMidi/MusicTimeRange.h"

DEFINE_LOG_CATEGORY_STATIC(LogUMusicClock, Log, All)

namespace MetasoundMusicSourceSmoothing
{
	extern bool bUseAnchoredAudioTime;
}

std::atomic<uint64> UMusicClock::NextTimerId = 1;

UMusicClock::UMusicClock()
{
}

void UMusicClock::BeginDestroy()
{
	UMidiClockUpdateSubsystem::StopTrackingMusicClock(this);
	Super::BeginDestroy();
}

void UMusicClock::SetSource(const TScriptInterface<IMusicSource>& InSource)
{
	SourceObject = InSource.GetObject();
	SourceInterfaceCache = InSource ? Cast<IMusicSource>(InSource.GetObject()) : nullptr;

	// Reset state when rebinding
	const EMusicClockState PrevClockState = CachedClockState;
	CachedClockState = EMusicClockState::Stopped;
	ResetPlayback();
	LastBroadcastBarBeat.Reset();
	LastBroadcastSection = FSongSection();
	bPlayStateChangedThisFrame = false;

	// Immediate, unlike the frame's other events: an unbound clock may never be updated again.
	if (PrevClockState != EMusicClockState::Stopped)
	{
		PlayStateEvent.Broadcast(EMusicClockState::Stopped);
	}
}

TScriptInterface<IMusicSource> UMusicClock::GetSource() const
{
	if (UObject* Obj = SourceObject.Get())
	{
		return TScriptInterface<IMusicSource>(Obj);
	}
	return {};
}

IMusicSource* UMusicClock::GetValidSource() const
{
	return SourceObject.IsValid() ? SourceInterfaceCache : nullptr;
}

void UMusicClock::SetOffsetMs(float InOffsetMs)
{
	RealTimeOffsetMs = InOffsetMs;
	// A new offset moves this clock's view, which is neither a seek nor a loop, even across one.
	LastOffsetJumps.Reset();
}

float UMusicClock::GetOffsetMs() const
{
	return RealTimeOffsetMs;
}

void UMusicClock::BroadcastEventsForGameFrame()
{
	if (!IsInGameThread())
	{
		return;
	}

	if (GFrameCounter == LastBroadcastFrame)
	{
		return;
	}
	LastBroadcastFrame = GFrameCounter;
	
	if (CurrentPos)
	{
		// A copy: a timer's delegate may reset this clock mid-update.
		UpdateTimers(FMidiSongPos(*CurrentPos));
	}
	BroadcastSongPosChanges();
	BroadcastTimeDiscontinuities();

	if (bPlayStateChangedThisFrame)
	{
		bPlayStateChangedThisFrame = false;
		PlayStateEvent.Broadcast(CachedClockState);
	}
}

FMusicTimerHandle UMusicClock::BP_AddTimer(const FMusicTimeInterval& TimeInterval, TOptional<FMusicTimestamp> StartTime, bool bLooping, FOnMusicalTimerExecute TimerDelegate)
{
	FOnMusicalTimerExecuteNative Lambda = FOnMusicalTimerExecuteNative::CreateLambda([TimerDelegate](const FMidiSongPos& SongPos)
	{
		TimerDelegate.ExecuteIfBound(SongPos);
	});

	return AddTimer(TimeInterval, StartTime, bLooping, Lambda);
}

FMusicTimerHandle UMusicClock::AddTimer(const FMusicTimeInterval& TimeInterval, TOptional<FMusicTimestamp> StartTime, bool bLooping, FOnMusicalTimerExecuteNative TimerDelegate)
{
	if (!StartTime.IsSet())
	{
		// With no position, the timer starts at bar 1.
		const FMusicTimestamp Now = CurrentPos ? CurrentPos->Timestamp : FMusicTimestamp{};
		StartTime = Quantize(Now, TimeInterval.Interval, EMidiFileQuantizeDirection::Down);
	}

	FMusicTimerHandle Handle(GetUniqueTimerId());
	
	PendingTimers.Add(MakeUnique<FMusicTimer>(
		Handle.GetUniqueIdentifier(),
		TimeInterval,
		StartTime.GetValue(),
		ECalibratedMusicTimebase::VideoRenderTime,
		bLooping,
		TimerDelegate));

	return Handle;
}

void UMusicClock::RemoveTimer(const FMusicTimerHandle& Handle)
{
	PendingTimers.RemoveAll([Handle](const TUniquePtr<FMusicTimer>& Timer) { return Timer && Timer->GetUniqueIdentifier() == Handle.GetUniqueIdentifier(); });

	// Do not remove these immediately as they may be currently being iterated on.
	// They will be removed as part of the update.
	for (TUniquePtr<FMusicTimer>& ActiveTimer : ActiveTimers)
	{
		if (ActiveTimer && ActiveTimer->GetUniqueIdentifier() == Handle.GetUniqueIdentifier())
		{
			ActiveTimer->Reset();
		}
	}
}

FMusicTimer* UMusicClock::FindTimer(const FMusicTimerHandle& Handle)
{
	const uint64 TimerId = Handle.GetUniqueIdentifier();

	for (TUniquePtr<FMusicTimer>& Timer : PendingTimers)
	{
		if (Timer && Timer->GetUniqueIdentifier() == TimerId)
		{
			return Timer.Get();
		}
	}

	for (TUniquePtr<FMusicTimer>& Timer : ActiveTimers)
	{
		if (Timer && Timer->GetUniqueIdentifier() == TimerId)
		{
			return Timer.Get();
		}
	}

	return nullptr;
}

void UMusicClock::PauseTimer(const FMusicTimerHandle& Handle, bool bPause)
{
	if (FMusicTimer* Timer = FindTimer(Handle))
	{
		Timer->SetPaused(bPause, CurrentPos);
	}
}

void UMusicClock::UpdateTimers(const FMidiSongPos& SongPos)
{
	ActiveTimers.Append(MoveTemp(PendingTimers));
	PendingTimers.Empty();

	using IteratorType = TArray<TUniquePtr<FMusicTimer>>::TIterator;
	for (IteratorType Iter = ActiveTimers.CreateIterator(); Iter; ++Iter)
	{
		TUniquePtr<FMusicTimer>& CurrentTimer = *Iter;
		if (!CurrentTimer || !CurrentTimer->GetUniqueIdentifier())
		{
			Iter.RemoveCurrentSwap();
			continue;
		}

		if (CurrentTimer->IsPaused())
		{
			CurrentTimer->UpdatePaused(SongPos);
			continue;
		}

		// Timers wait while the source has no song maps.
		const ISongMapEvaluator* SongMaps = GetSongMaps();
		if (SongMaps && CurrentTimer->Update(SongPos, *SongMaps))
		{
			Iter.RemoveCurrentSwap();
		}

		// A delegate reset this clock: the rest wait for its next position.
		if (!CurrentPos)
		{
			return;
		}
	}
}

FMusicTimestamp UMusicClock::Quantize(const FMusicTimestamp& Time, EMidiClockSubdivisionQuantization QuantizationInterval, EMidiFileQuantizeDirection InDirection) const
{
	const ISongMapEvaluator* MapEvaluator = GetSongMaps();
	if (!MapEvaluator)
	{
		return Time;
	}

	float Tick = MapEvaluator->MusicTimestampToTick(Time);
	int32 QuantizedTick = MapEvaluator->QuantizeTickToNearestSubdivision(FMath::FloorToInt32(Tick), InDirection, QuantizationInterval);
	return MapEvaluator->TickToMusicTimestamp(QuantizedTick);
}

void UMusicClock::UpdateForGameFrame()
{
	if (!IsInGameThread())
	{
		return;
	}

	if (GFrameCounter == LastUpdateFrame)
	{
		return;
	}

	IMusicSource* SourcePtr = GetValidSource();
	if (!SourcePtr)
	{
		// Source was destroyed — transition to Stopped if we weren't already
		if (SourceInterfaceCache != nullptr)
		{
			SourceInterfaceCache = nullptr;
		}
		if (CachedClockState != EMusicClockState::Stopped)
		{
			CachedClockState = EMusicClockState::Stopped;
			ResetPlayback();
			bPlayStateChangedThisFrame = true;
		}
		LastUpdateFrame = GFrameCounter;
		return;
	}

	EMusicClockState PrevClockState = CachedClockState;
	Harmonix::ESourceState SourceState = SourcePtr->GetSourceState();

	// An anchored offset clock reads the song at its own time: its position, the jumps it crossed, and the transport,
	// so a lagging clock plays on into a stop until it reaches it. Before the first anchor there was no song, so it
	// is stopped and unset. Only a MetaSound source tracks anchors; any other keeps the old arithmetic.
	// TODO FORT-1201491 - put GetSongTimeAtPlatformTime on IMusicSource instead. URuntimeMusicSource could answer it too,
	// wherever its ITimeSource can relate its own time to platform time.
	const UMetasoundMusicSource* AnchoredSource =
		MetasoundMusicSourceSmoothing::bUseAnchoredAudioTime ? Cast<const UMetasoundMusicSource>(SourcePtr) : nullptr;
	const bool bAnchoredOffset = RealTimeOffsetMs != 0.f && AnchoredSource
		&& (SourceState == Harmonix::ESourceState::Running || SourceState == Harmonix::ESourceState::Stopped);
	const double NowSeconds = FPlatformTime::Seconds();
	TOptional<FMetasoundMusicSourceTime> OffsetSongTime;
	if (bAnchoredOffset)
	{
		OffsetSongTime = AnchoredSource->GetSongTimeAtPlatformTime(NowSeconds, RealTimeOffsetMs / 1000.0);
		using HarmonixMetasound::EMusicPlayerTransportState;
		if (!OffsetSongTime.IsSet())
		{
			SourceState = Harmonix::ESourceState::Stopped;
		}
		else if (HarmonixMetasound::Analysis::IsTransportAdvancing(OffsetSongTime->TransportState))
		{
			SourceState = Harmonix::ESourceState::Running;
		}
		else if (OffsetSongTime->TransportState == EMusicPlayerTransportState::Pausing
			|| OffsetSongTime->TransportState == EMusicPlayerTransportState::Paused)
		{
			// A lagging clock still in a pause the source has left holds its position, as the source did.
			SourceState = Harmonix::ESourceState::Paused;
		}
		else
		{
			SourceState = Harmonix::ESourceState::Stopped;
		}
	}

	// Derive the new clock state from the source
	EMusicClockState NewClockState;
	switch (SourceState)
	{
	case Harmonix::ESourceState::Running:   NewClockState = EMusicClockState::Running; break;
	case Harmonix::ESourceState::Paused:    NewClockState = EMusicClockState::Paused; break;
	case Harmonix::ESourceState::Preparing: NewClockState = EMusicClockState::Stopped; break;
	case Harmonix::ESourceState::Stopped:   NewClockState = EMusicClockState::Stopped; break;
	default:                                NewClockState = EMusicClockState::Stopped; break;
	}
	CachedClockState = NewClockState;

	if (SourceState == Harmonix::ESourceState::Running)
	{
		PrevPos = CurrentPos;

		if (bAnchoredOffset)
		{
			// Running, so the lookup answered. The jumps since last frame at this offset, looked up again when the
			// offset is new so that moving it is never one. The first frame has nothing to compare, and starting is none.
			TOptional<FMetasoundMusicSourceJumps> Previous = LastOffsetJumps;
			if (!Previous.IsSet() && LastAnchoredLookupSeconds.IsSet())
			{
				if (const TOptional<FMetasoundMusicSourceTime> Then =
					AnchoredSource->GetSongTimeAtPlatformTime(*LastAnchoredLookupSeconds, RealTimeOffsetMs / 1000.0))
				{
					Previous = Then->Jumps;
				}
			}
			bSeekedThisFrame = Previous && OffsetSongTime->Jumps.SeekedSince(*Previous);
			bLoopedThisFrame = Previous && OffsetSongTime->Jumps.LoopedSince(*Previous) && !bSeekedThisFrame;
			CurrentPos = OffsetSongTime->SongPos;
		}
		else
		{
			bSeekedThisFrame = SourcePtr->SeekedThisFrame();

			if (SourcePtr->GetLoopRegion())
			{
				if (bSeekedThisFrame)
				{
					// A seek re-enters the first-pass rule.
					bSourceHasLooped = false;
				}
				else if (SourcePtr->LoopedThisFrame())
				{
					bSourceHasLooped = true;
				}
			}

			if (RealTimeOffsetMs == 0.f)
			{
				CurrentPos = SourcePtr->TryGetCurrentSongPos();
				bLoopedThisFrame = SourcePtr->LoopedThisFrame();
			}
			else if (const TOptional<FMidiSongPos> ParentPos = SourcePtr->TryGetCurrentSongPos())
			{
				CurrentPos = ComputeSongPosAtRealTimeOffset(SourcePtr, *ParentPos, bLoopedThisFrame);
			}
			else
			{
				// No parent time means no offset time either.
				CurrentPos.Reset();
				bLoopedThisFrame = false;
			}
		}
		// Unset on any frame without that lookup, so the next one looks last frame up again at its own offset.
		LastOffsetJumps = OffsetSongTime ? OffsetSongTime->Jumps : TOptional<FMetasoundMusicSourceJumps>();
		LastAnchoredLookupSeconds = AnchoredSource ? NowSeconds : TOptional<double>();
	}
	else if (SourceState == Harmonix::ESourceState::Stopped)
	{
		// Also re-enters the loop first-pass rule for a stop then restart.
		if (PrevClockState != EMusicClockState::Stopped)
		{
			ResetPlayback();
		}
	}
	else if (SourceState == Harmonix::ESourceState::Preparing)
	{
		// Preparing = intent to run, but no data yet. Reset position to zero
		// so we don't report stale data, but don't broadcast events.
		if (PrevClockState != EMusicClockState::Stopped)
		{
			CurrentPos.Reset();
			PrevPos.Reset();
		}
		bLoopedThisFrame = false;
		bSeekedThisFrame = false;
		bSourceHasLooped = false;
		LastOffsetJumps.Reset();
		LastAnchoredLookupSeconds.Reset();
	}
	else // Paused
	{
		// When paused, keep current position frozen.
		bLoopedThisFrame = false;
		bSeekedThisFrame = false;
	}

	// Latched, not broadcast: every event this clock owes goes out in BroadcastEventsForGameFrame.
	if (NewClockState != PrevClockState)
	{
		bPlayStateChangedThisFrame = true;
	}

	LastUpdateFrame = GFrameCounter;
}

EMusicClockState UMusicClock::GetState() const
{
	return CachedClockState;
}

const TOptional<FMidiSongPos>& UMusicClock::TryGetCurrentSongPos() const
{
	return CurrentPos;
}

const TOptional<FMidiSongPos>& UMusicClock::TryGetPreviousSongPos() const
{
	return PrevPos;
}

// Blueprint only; C++ calls TryGetCurrentSongPos.
FMidiSongPos UMusicClock::GetCurrentSongPos(bool& bIsValid) const
{
	bIsValid = CurrentPos.IsSet();
	return CurrentPos.Get(FMidiSongPos::NoSongPos);
}

// Blueprint only; C++ calls TryGetPreviousSongPos.
FMidiSongPos UMusicClock::GetPreviousSongPos(bool& bIsValid) const
{
	bIsValid = PrevPos.IsSet();
	return PrevPos.Get(FMidiSongPos::NoSongPos);
}

float UMusicClock::GetDeltaBar() const
{
	// PrevPos holds still while paused, so only a running clock moves.
	return (CachedClockState == EMusicClockState::Running && CurrentPos && PrevPos)
		? CurrentPos->BarsIncludingCountIn - PrevPos->BarsIncludingCountIn : 0.f;
}

float UMusicClock::GetDeltaBeat() const
{
	return (CachedClockState == EMusicClockState::Running && CurrentPos && PrevPos)
		? CurrentPos->BeatsIncludingCountIn - PrevPos->BeatsIncludingCountIn : 0.f;
}

bool UMusicClock::LoopedThisFrame() const
{
	return bLoopedThisFrame;
}

bool UMusicClock::SeekedThisFrame() const
{
	return bSeekedThisFrame;
}

TOptional<Harmonix::FMusicTimeRange> UMusicClock::GetLoopRegion() const
{
	IMusicSource* SourcePtr = GetValidSource();
	return SourcePtr ? SourcePtr->GetLoopRegion() : TOptional<Harmonix::FMusicTimeRange>();
}

const ISongMapEvaluator* UMusicClock::GetSongMaps() const
{
	IMusicSource* SourcePtr = GetValidSource();
	if (SourcePtr)
	{
		return SourcePtr->GetCurrentSongMapEvaluator();
	}
	return nullptr;
}

float UMusicClock::GetSongLengthMs() const
{
	if (const ISongMapEvaluator* Maps = GetSongMaps())
	{
		return Maps->GetSongLengthMs();
	}
	return 0.f;
}

float UMusicClock::GetSongRemainingMs() const
{
	float LengthMs = GetSongLengthMs();
	if (LengthMs <= 0.f)
	{
		return 0.f;
	}
	if (!CurrentPos)
	{
		return LengthMs;
	}
	return FMath::Max(0.f, LengthMs - (CurrentPos->SecondsIncludingCountIn * 1000.f));
}

TOptional<FVector> UMusicClock::TryGetAudioSourceLocation() const
{
	IMusicSource* SourcePtr = GetValidSource();
	if (SourcePtr)
	{
		return SourcePtr->TryGetAudioSourceLocation();
	}
	return {};
}

#if !UE_BUILD_SHIPPING
FString UMusicClock::GetDisplayName() const
{
	IMusicSource* SourcePtr = GetValidSource();
	if (SourcePtr)
	{
		return SourcePtr->GetDisplayName();
	}
	return TEXT("UMusicClock (no source)");
}
#endif

TOptional<FMidiSongPos> UMusicClock::ComputeSongPosAtRealTimeOffset(const IMusicSource* Source, const FMidiSongPos& ParentPos,
	bool& bOutLooped) const
{
	bOutLooped = false;

	const ISongMapEvaluator* Maps = Source->GetCurrentSongMapEvaluator();
	if (!Maps)
	{
		// No maps to evaluate against — keep the last known position.
		return CurrentPos;
	}

	const float ParentMs = ParentPos.SecondsIncludingCountIn * 1000.f;
	// The real-time offset lands on a song-time position, so at any speed but 1 it is off by RealTimeOffsetMs times
	// (1 - speed). An anchored clock reads its own time instead and never comes here.
	float SongMs = ParentMs + RealTimeOffsetMs;

	TOptional<Harmonix::FMusicTimeRange> LoopRange = Source->GetLoopRegion();
	if (LoopRange)
	{
		// ToTimeRange reports seconds, but everything below is milliseconds.
		const Harmonix::FTimeRange LoopRangeSeconds = LoopRange->ToTimeRange(*Maps);
		const float LoopLengthMs = static_cast<float>(LoopRangeSeconds.GetLength() * 1000.0);
		const float LoopStartMs = static_cast<float>(LoopRangeSeconds.GetStart() * 1000.0);
		if (LoopLengthMs > 0.f)
		{
			// A negative (sub-loop-start) offset only wraps once the source has looped.
			if (bSourceHasLooped || SongMs >= LoopStartMs)
			{
				const float RelativeMs = FMath::Fmod((SongMs - LoopStartMs) + LoopLengthMs, LoopLengthMs);
				SongMs = LoopStartMs + RelativeMs;
			}

			// Detect a loop crossing as a jump back in time — but only once we have a
			// previous position to compare against, and not as the result of a seek.
			if (PrevPos && !bSeekedThisFrame)
			{
				const float PrevMs = PrevPos->SecondsIncludingCountIn * 1000.f;
				bOutLooped = PrevMs > SongMs;
			}
		}
	}

	FMidiSongPos Result;
	Result.SetByMs(SongMs, *Maps, ParentPos.Speed);
	return Result;
}

void UMusicClock::ResetPlayback()
{
	CurrentPos.Reset();
	PrevPos.Reset();
	bLoopedThisFrame = false;
	bSeekedThisFrame = false;
	bSourceHasLooped = false;
	LastOffsetJumps.Reset();
	LastAnchoredLookupSeconds.Reset();
}

void UMusicClock::BroadcastTimeDiscontinuities()
{
	// A first position is no discontinuity.
	if (!CurrentPos || !PrevPos || (!bSeekedThisFrame && !bLoopedThisFrame))
	{
		return;
	}

	// A listener may reset this clock mid-broadcast: work from copies, and stop once a reset has cleared the position.
	const FMidiSongPos Previous(*PrevPos);
	const FMidiSongPos Current(*CurrentPos);
	const bool bLooped = bLoopedThisFrame;
	if (bSeekedThisFrame)
	{
		MusicTimeDiscontinuityEvent.Broadcast(EMusicTimeDiscontinuityType::Seek, Previous, Current);
		if (!CurrentPos)
		{
			return;
		}
	}
	if (bLooped)
	{
		MusicTimeDiscontinuityEvent.Broadcast(EMusicTimeDiscontinuityType::Loop, Previous, Current);
	}
}

void UMusicClock::BroadcastSongPosChanges()
{
	if (!CurrentPos)
	{
		return;
	}
	// A listener may reset this clock mid-broadcast: work from a copy, record the bar and beat before broadcasting,
	// and stop once a reset has cleared the record.
	const FMidiSongPos Pos = *CurrentPos;

	const int32 CurrBar = FMath::FloorToInt32(Pos.BarsIncludingCountIn);
	const int32 CurrBeat = FMath::FloorToInt32(Pos.BeatsIncludingCountIn);
	const bool bNewBar = !LastBroadcastBarBeat || LastBroadcastBarBeat->Bar != CurrBar;
	const bool bNewBeat = !LastBroadcastBarBeat || LastBroadcastBarBeat->Beat != CurrBeat;
	LastBroadcastBarBeat = FBroadcastBarBeat{ CurrBar, CurrBeat };

	if (bNewBar)
	{
		BarEvent.Broadcast(Pos);
		if (!LastBroadcastBarBeat)
		{
			return;
		}
	}

	if (bNewBeat)
	{
		BeatEvent.Broadcast(Pos);
		if (!LastBroadcastBarBeat)
		{
			return;
		}
	}

	const FSongSection& SongSection = Pos.CurrentSongSection;
	if (LastBroadcastSection != SongSection)
	{
		LastBroadcastSection = SongSection;
		SectionEvent.Broadcast(Pos);
	}
}
