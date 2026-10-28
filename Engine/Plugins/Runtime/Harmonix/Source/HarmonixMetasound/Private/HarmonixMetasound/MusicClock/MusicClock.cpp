// Copyright Epic Games, Inc. All Rights Reserved.

#include "HarmonixMetasound/MusicClock/MusicClock.h"
#include "HarmonixMetasound/MusicSource/MetasoundMusicSource.h"
#include "HarmonixMetasound/Subsystems/MidiClockUpdateSubsystem.h"
#include "HarmonixMidi/MusicTimeRange.h"

DEFINE_LOG_CATEGORY_STATIC(LogUMusicClock, Log, All)

// au.MusicClockComponent.UseAnchoredAudioTime lives with the clock driver, so every history consumer switches together.
namespace MetasoundMusicClockDriver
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
	LastBroadcastBar = -1;
	LastBroadcastBeat = -1;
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
	OffsetMs = InOffsetMs;
	// A new offset moves this clock's view, which is neither a seek nor a loop, even across one.
	LastOffsetJumpCounts.Reset();
}

float UMusicClock::GetOffsetMs() const
{
	return OffsetMs;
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
	
	UpdateTimers(CurrentPos);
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
	FSimpleDelegate Lambda = FSimpleDelegate::CreateLambda([TimerDelegate]()
	{
		TimerDelegate.ExecuteIfBound();
	});

	return AddTimer(TimeInterval, StartTime, bLooping, Lambda);
}

FMusicTimerHandle UMusicClock::AddTimer(const FMusicTimeInterval& TimeInterval, TOptional<FMusicTimestamp> StartTime, bool bLooping, FSimpleDelegate TimerDelegate)
{
	if (!StartTime.IsSet())
	{
		StartTime = Quantize(GetCurrentTimestamp(), TimeInterval.Interval, EMidiFileQuantizeDirection::Down);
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
	FMusicTimer* Timer = FindTimer(Handle);
	if (!Timer || bPause == Timer->IsPaused())
	{
		return;
	}
	
	const FMusicTimestamp CurrentTimestamp = CurrentPos.Timestamp;
	if (bPause)
	{
		Timer->PausedTime = CurrentTimestamp;
	}
	else
	{
		const FTimeSignature LastFrameTimeSignature(CurrentPos.TimeSigNumerator, CurrentPos.TimeSigDenominator);

		const FMusicTimestamp& PausedTime = Timer->PausedTime.GetValue();
		const int32 BeatsPerBar = LastFrameTimeSignature.Numerator;
		const float CurrentAbsoluteBeats = float(CurrentTimestamp.Bar - 1) * BeatsPerBar + (CurrentTimestamp.Beat - 1.0f);
		const float PausedAbsoluteBeats = float(PausedTime.Bar - 1) * BeatsPerBar + (PausedTime.Beat - 1.0f);
		const float PausedDeltaBeats = CurrentAbsoluteBeats - PausedAbsoluteBeats;
		Harmonix::IncrementTimestampByBeats(Timer->StartTime, PausedDeltaBeats, LastFrameTimeSignature);
		Timer->PausedTime.Reset();
	}
}

void UMusicClock::UpdateTimers(const FMidiSongPos& SongPos)
{
	ActiveTimers.Append(MoveTemp(PendingTimers));
	PendingTimers.Empty();

	const FMusicTimestamp& CurrentMusicalTimestamp = SongPos.Timestamp;
	const FTimeSignature TimeSignature(SongPos.TimeSigNumerator, SongPos.TimeSigDenominator);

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
			continue;
		}

		if (CurrentTimer->Update(CurrentMusicalTimestamp, TimeSignature))
		{
			Iter.RemoveCurrentSwap();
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

		bSeekedThisFrame = SourcePtr->SeekedThisFrame();

		// Only a MetaSound source tracks anchors; any other, or one with no answer yet, keeps the old arithmetic.
		// TODO - put GetSongTimeAtPlatformTime on IMusicSource instead. URuntimeMusicSource could answer it too,
		// wherever its ITimeSource can relate its own time to platform time.
		TOptional<double> AnchoredOffsetSeconds;
		TOptional<HarmonixMetasound::Analysis::FJumpCounts> OffsetJumpCounts;
		TOptional<bool> AnchoredLooped;
		const UMetasoundMusicSource* AnchoredSource = Cast<const UMetasoundMusicSource>(SourcePtr);
		if (OffsetMs != 0.f && MetasoundMusicClockDriver::bUseAnchoredAudioTime && AnchoredSource)
		{
			// How far the song moves across that much real time, and whether a seek or loop was crossed, all at
			// this clock's own lookup. A negative OffsetMs then sees one when its position jumps, not before.
			const double NowSeconds = FPlatformTime::Seconds();
			const TOptional<FMetasoundMusicSourceTime> SongNow = AnchoredSource->GetSongTimeAtPlatformTime(NowSeconds);
			const TOptional<FMetasoundMusicSourceTime> SongAtOffset =
				AnchoredSource->GetSongTimeAtPlatformTime(NowSeconds, OffsetMs / 1000.0);
			if (SongNow.IsSet() && SongAtOffset.IsSet())
			{
				AnchoredOffsetSeconds = SongAtOffset->SongSeconds - SongNow->SongSeconds;
				if (LastOffsetJumpCounts.IsSet())
				{
					bSeekedThisFrame = LastOffsetJumpCounts->Seek != SongAtOffset->JumpCounts.Seek;
					// A lookahead reaches a loop before it renders, so ComputeOffsetSongPos's position check stands.
					if (OffsetMs < 0.f)
					{
						AnchoredLooped = LastOffsetJumpCounts->Loop != SongAtOffset->JumpCounts.Loop;
					}
				}
				else
				{
					// With nothing to compare yet: a lagging clock reaches any jump later through its counts,
					// so it reports none now. A lookahead already passed the source's seek, so that flag stands.
					AnchoredLooped = false;
					if (OffsetMs < 0.f)
					{
						bSeekedThisFrame = false;
					}
				}
				OffsetJumpCounts = SongAtOffset->JumpCounts;
			}
		}
		// Unset on any frame without that lookup, so resuming one cannot report what the source already did.
		LastOffsetJumpCounts = OffsetJumpCounts;

		const TOptional<Harmonix::FMusicTimeRange> SourceLoopRange = SourcePtr->GetLoopRegion();
		if (SourceLoopRange)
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

		if (OffsetMs == 0.f)
		{
			CurrentPos = SourcePtr->GetCurrentSongPos();
			bLoopedThisFrame = SourcePtr->LoopedThisFrame();
		}
		else
		{
			CurrentPos = ComputeOffsetSongPos(SourcePtr, AnchoredOffsetSeconds, bLoopedThisFrame);
			if (AnchoredLooped.IsSet())
			{
				bLoopedThisFrame = *AnchoredLooped;
			}
		}

		DeltaBarF = CurrentPos.BarsIncludingCountIn - PrevPos.BarsIncludingCountIn;
		DeltaBeatF = CurrentPos.BeatsIncludingCountIn - PrevPos.BeatsIncludingCountIn;

		UpdatePlaybackRate(CurrentPos, SourcePtr->GetCurrentClockAdvanceRate());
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
			DeltaBarF = 0.f;
			DeltaBeatF = 0.f;
		}
		bLoopedThisFrame = false;
		bSeekedThisFrame = false;
		bSourceHasLooped = false;
		LastOffsetJumpCounts.Reset();
	}
	else // Paused
	{
		// When paused, keep current position frozen. Zero out deltas.
		DeltaBarF = 0.f;
		DeltaBeatF = 0.f;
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

const FMidiSongPos& UMusicClock::GetCurrentSongPos() const
{
	return CurrentPos;
}

const FMidiSongPos& UMusicClock::GetPreviousSongPos() const
{
	return PrevPos;
}

float UMusicClock::GetSecondsIncludingCountIn() const
{
	return CurrentPos.SecondsIncludingCountIn;
}

float UMusicClock::GetSecondsFromBarOne() const
{
	return CurrentPos.SecondsFromBarOne;
}

float UMusicClock::GetBarsIncludingCountIn() const
{
	return CurrentPos.BarsIncludingCountIn;
}

float UMusicClock::GetBeatsIncludingCountIn() const
{
	return CurrentPos.BeatsIncludingCountIn;
}

FMusicTimestamp UMusicClock::GetCurrentTimestamp() const
{
	return CurrentPos.Timestamp;
}

float UMusicClock::GetCurrentTempo() const
{
	return Tempo;
}

float UMusicClock::GetCurrentBeatsPerMinute() const
{
	ensure(TimeSignatureDenom != 0 || Tempo == 0);
	return Tempo * TimeSignatureDenom / 4.0f;
}

float UMusicClock::GetCurrentBeatsPerSecond() const
{
	return CurrentBeatsPerSecondCached;
}

float UMusicClock::GetCurrentBarsPerSecond() const
{
	return CurrentBarsPerSecondCached;
}

float UMusicClock::GetCurrentClockAdvanceRate() const
{
	return ClockAdvanceRate;
}

void UMusicClock::GetCurrentTimeSignature(int& OutNumerator, int& OutDenominator) const
{
	OutNumerator = TimeSignatureNum;
	OutDenominator = TimeSignatureDenom;
}

FString UMusicClock::GetCurrentSectionName() const
{
	return CurrentPos.CurrentSongSection.Name;
}

int32 UMusicClock::GetCurrentSectionIndex() const
{
	const ISongMapEvaluator* Maps = GetSongMaps();
	if (Maps)
	{
		return Maps->GetSectionIndexAtTick(CurrentPos.CurrentSongSection.StartTick);
	}
	return -1;
}

float UMusicClock::GetCurrentSectionStartMs() const
{
	const ISongMapEvaluator* Maps = GetSongMaps();
	if (Maps)
	{
		return Maps->TickToMs(CurrentPos.CurrentSongSection.StartTick);
	}
	return 0.f;
}

float UMusicClock::GetCurrentSectionLengthMs() const
{
	const ISongMapEvaluator* Maps = GetSongMaps();
	if (Maps)
	{
		return Maps->TickToMs(CurrentPos.CurrentSongSection.LengthTicks);
	}
	return 0.f;
}

float UMusicClock::GetDistanceFromCurrentBeat() const
{
	return CurrentPos.BeatsIncludingCountIn - FMath::FloorToFloat(CurrentPos.BeatsIncludingCountIn);
}

float UMusicClock::GetDistanceToNextBeat() const
{
	return 1.0f - GetDistanceFromCurrentBeat();
}

float UMusicClock::GetDistanceToClosestBeat() const
{
	float Dist = GetDistanceFromCurrentBeat();
	return FMath::Min(Dist, 1.0f - Dist);
}

float UMusicClock::GetDistanceFromCurrentBar() const
{
	return CurrentPos.BarsIncludingCountIn - FMath::FloorToFloat(CurrentPos.BarsIncludingCountIn);
}

float UMusicClock::GetDistanceToNextBar() const
{
	return 1.0f - GetDistanceFromCurrentBar();
}

float UMusicClock::GetDistanceToClosestBar() const
{
	float Dist = GetDistanceFromCurrentBar();
	return FMath::Min(Dist, 1.0f - Dist);
}

float UMusicClock::GetDeltaBar() const
{
	return DeltaBarF;
}

float UMusicClock::GetDeltaBeat() const
{
	return DeltaBeatF;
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
	const ISongMapEvaluator* Maps = GetSongMaps();
	if (Maps)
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
	return FMath::Max(0.f, LengthMs - (CurrentPos.SecondsIncludingCountIn * 1000.f));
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

FMidiSongPos UMusicClock::ComputeOffsetSongPos(const IMusicSource* Source, TOptional<double> AnchoredOffsetSeconds,
	bool& bOutLooped) const
{
	bOutLooped = false;

	const FMidiSongPos& ParentPos = Source->GetCurrentSongPos();
	if (!ParentPos.IsValid())
	{
		// No parent time means no offset time either.
		return FMidiSongPos();
	}

	const ISongMapEvaluator* Maps = Source->GetCurrentSongMapEvaluator();
	if (!Maps)
	{
		// No maps to evaluate against — keep the last known position.
		return CurrentPos;
	}

	const float ParentMs = ParentPos.SecondsIncludingCountIn * 1000.f;
	// Old path: OffsetMs is real elapsed time but lands on a song-time position, so at any speed but 1
	// it is off by OffsetMs times (1 - speed). The anchored path measures the offset in song time instead.
	float OffsetTimeMs = ParentMs + OffsetMs;
	if (AnchoredOffsetSeconds.IsSet())
	{
		OffsetTimeMs = ParentMs + static_cast<float>(*AnchoredOffsetSeconds * 1000.0);
	}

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
			if (bSourceHasLooped || OffsetTimeMs >= LoopStartMs)
			{
				const float RelativeMs = FMath::Fmod((OffsetTimeMs - LoopStartMs) + LoopLengthMs, LoopLengthMs);
				OffsetTimeMs = LoopStartMs + RelativeMs;
			}

			// Detect a loop crossing as a jump back in time — but only once we have a
			// previous position to compare against, and not as the result of a seek.
			if (PrevPos.IsValid() && !bSeekedThisFrame)
			{
				const float PrevMs = PrevPos.SecondsIncludingCountIn * 1000.f;
				bOutLooped = PrevMs > OffsetTimeMs;
			}
		}
	}

	FMidiSongPos Result;
	Result.SetByTime(OffsetTimeMs, *Maps);
	return Result;
}

void UMusicClock::ResetPlayback()
{
	CurrentPos.Reset();
	PrevPos.Reset();
	DeltaBarF = 0.f;
	DeltaBeatF = 0.f;
	Tempo = 0.f;
	TimeSignatureNum = 0;
	TimeSignatureDenom = 0;
	CurrentBeatsPerSecondCached = 0.f;
	CurrentBarsPerSecondCached = 0.f;
	ClockAdvanceRate = 1.f;
	bLoopedThisFrame = false;
	bSeekedThisFrame = false;
	bSourceHasLooped = false;
	LastOffsetJumpCounts.Reset();
}

void UMusicClock::UpdatePlaybackRate(const FMidiSongPos& SongPos, float InClockAdvanceRate)
{
	bool bChanged = false;

	if (!FMath::IsNearlyEqual(Tempo, SongPos.Tempo))
	{
		Tempo = SongPos.Tempo;
		bChanged = true;
	}
	if (!FMath::IsNearlyEqual(ClockAdvanceRate, InClockAdvanceRate))
	{
		ClockAdvanceRate = InClockAdvanceRate;
		bChanged = true;
	}
	if (TimeSignatureNum != SongPos.TimeSigNumerator || TimeSignatureDenom != SongPos.TimeSigDenominator)
	{
		TimeSignatureNum = SongPos.TimeSigNumerator;
		TimeSignatureDenom = SongPos.TimeSigDenominator;
		bChanged = true;
	}

	if (bChanged)
	{
		float BPM = GetCurrentBeatsPerMinute();
		CurrentBeatsPerSecondCached = (BPM / 60.0f) * ClockAdvanceRate;
		CurrentBarsPerSecondCached = (TimeSignatureNum > 0) ? (CurrentBeatsPerSecondCached / TimeSignatureNum) : 0.f;
	}
}

void UMusicClock::BroadcastTimeDiscontinuities()
{
	if (!bSeekedThisFrame && !bLoopedThisFrame)
	{
		return;
	}

	if (bSeekedThisFrame)
	{
		MusicTimeDiscontinuityEvent.Broadcast(EMusicTimeDiscontinuityType::Seek, PrevPos, CurrentPos);
	}
	if (bLoopedThisFrame)
	{
		MusicTimeDiscontinuityEvent.Broadcast(EMusicTimeDiscontinuityType::Loop, PrevPos, CurrentPos);
	}
}

void UMusicClock::BroadcastSongPosChanges()
{
	if (!CurrentPos.IsValid())
	{
		return;
	}

	const int32 CurrBar = FMath::FloorToInt32(CurrentPos.BarsIncludingCountIn);
	if (LastBroadcastBar != CurrBar)
	{
		BarEvent.Broadcast(CurrentPos.Timestamp.Bar);
		LastBroadcastBar = CurrBar;
	}

	const int32 CurrBeat = FMath::FloorToInt32(CurrentPos.BeatsIncludingCountIn);
	if (LastBroadcastBeat != CurrBeat)
	{
		BeatEvent.Broadcast(CurrBeat, FMath::FloorToInt32(CurrentPos.Timestamp.Beat));
		LastBroadcastBeat = CurrBeat;
	}

	const FSongSection& SongSection = CurrentPos.CurrentSongSection;
	if (LastBroadcastSection.StartTick != SongSection.StartTick || LastBroadcastSection.LengthTicks != SongSection.LengthTicks)
	{
		const ISongMapEvaluator* Maps = GetSongMaps();
		if (Maps)
		{
			float SectionStartMs = Maps->TickToMs(SongSection.StartTick);
			float SectionLengthMs = Maps->TickToMs(SongSection.LengthTicks);
			SectionEvent.Broadcast(SongSection.Name, SectionStartMs, SectionLengthMs);
		}
		LastBroadcastSection = FSongSection(SongSection.Name, SongSection.StartTick, SongSection.LengthTicks);
	}
}
