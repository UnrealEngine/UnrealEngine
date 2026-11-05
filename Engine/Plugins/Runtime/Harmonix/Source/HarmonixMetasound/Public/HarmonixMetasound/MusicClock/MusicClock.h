// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "HarmonixMetasound/Components/MusicTimerHandle.h"
#include "HarmonixMetasound/Components/MusicTimerManager.h"
#include "HarmonixMetasound/MusicClock/MusicClockState.h"
#include "HarmonixMetasound/Analysis/MidiClockSongPos.h"
#include "HarmonixMetasound/MusicSource/MusicSource.h"
#include "HarmonixMidi/MidiSongPos.h"
#include "HarmonixMidi/SongMaps.h"

#include "MusicClock.generated.h"

#define UE_API HARMONIXMETASOUND_API

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FMusicClockBeatEvent, int, BeatNumber, int, BeatInBar);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FMusicClockBarEvent, int, BarNumber);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FMusicClockSectionEvent, const FString&, SectionName, float, SectionStartMs, float, SectionLengthMs);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FMusicClockPlayStateEvent, EMusicClockState, State);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FMusicClockTimeDiscontinuityEvent, EMusicTimeDiscontinuityType, Type, const FMidiSongPos&, PreviousPos, const FMidiSongPos&, NewPos);

/**
 * A read-only view into a music source's time.
 *
 * UMusicClock does not own or control playback. It observes an IMusicSource
 * and provides:
 *   - Current/previous musical position (FMidiSongPos)
 *   - Tempo, time signature, BPM queries
 *   - Beat/bar/section event broadcasting
 *   - Song map delegation for time conversions
 *
 * A single UMusicClock represents a single time stream. Calibrated streams
 * (experienced, video render) are separate clocks on the same source, each
 * with its own offset.
 */
UCLASS(MinimalAPI, BlueprintType)
class UMusicClock : public UObject
{
	GENERATED_BODY()

public:
	UE_API UMusicClock();
	UE_API virtual void BeginDestroy() override;

	/** Bind this clock to a music source. The clock becomes a read-only view into that source. */
	UFUNCTION(BlueprintCallable, Category = "MusicClock")
	UE_API void SetSource(const TScriptInterface<IMusicSource>& InSource);

	/** Get the source this clock is bound to. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API TScriptInterface<IMusicSource> GetSource() const;

	// ---- Calibration Offset ----

	/** Set a constant real-time (wall-clock) offset in milliseconds applied to the source's time. Positive = ahead, negative = behind. */
	UFUNCTION(BlueprintCallable, Category = "MusicClock")
	UE_API void SetOffsetMs(float InOffsetMs);

	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetOffsetMs() const;

	/**
	 * Update the clock for the current game frame.
	 * Called by the update subsystem. Pulls position from the source and computes deltas
	 */
	UE_API void UpdateForGameFrame();

	/**
	 * Fire everything this clock owes for the frame: timers, beat/bar/section changes, play
	 * state changes, and discontinuities.
	 */
	UE_API void BroadcastEventsForGameFrame();

	// ---- Timers ----

	/**
	 * Add a timer that fires once the interval has elapsed from StartTime, measured in musical
	 * position on this clock.
	 *
	 * @param TimeInterval  Interval configuration for the timer.
	 * @param StartTime     Time the interval is measured from. Leave unset to start from the
	 *                      current position, snapped back to the previous interval boundary.
	 * @param bLooping      Whether the timer re-arms after firing.
	 * @param TimerDelegate Delegate executed when the timer fires.
	 */
	UFUNCTION(BlueprintCallable, Category = "MusicClock|Timer")
	UE_API FMusicTimerHandle BP_AddTimer(const FMusicTimeInterval& TimeInterval, TOptional<FMusicTimestamp> StartTime, bool bLooping, FOnMusicalTimerExecute TimerDelegate);

	/** Native equivalent of BP_AddTimer. */
	UE_API FMusicTimerHandle AddTimer(const FMusicTimeInterval& TimeInterval, TOptional<FMusicTimestamp> StartTime, bool bLooping, FSimpleDelegate TimerDelegate);

	UFUNCTION(BlueprintCallable, Category = "MusicClock|Timer")
	UE_API void RemoveTimer(const FMusicTimerHandle& Handle);

	UFUNCTION(BlueprintCallable, Category = "MusicClock|Timer")
	UE_API void PauseTimer(const FMusicTimerHandle& Handle, bool bPause);

	/**
	 * Snap a musical time to the nearest subdivision boundary.
	 * Returns Time unchanged when the source has no song maps to quantize against.
	 */
	UFUNCTION(BlueprintCallable, Category = "MusicClock|Timer")
	UE_API FMusicTimestamp Quantize(const FMusicTimestamp& Time, EMidiClockSubdivisionQuantization QuantizationInterval, EMidiFileQuantizeDirection InDirection) const;

	// ---- State ----

	/** Get the current clock state (Stopped, Paused, Running). */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API EMusicClockState GetState() const;

	// ---- Position ----

	/** Get the current musical position for this frame. Unset until the source has one. */
	UE_API const TOptional<FMidiSongPos>& TryGetCurrentSongPos() const;

	/** Get the previous frame's musical position. Unset when there was none. */
	UE_API const TOptional<FMidiSongPos>& TryGetPreviousSongPos() const;

	/** The song position. Is Valid is false until the song has started and a position is known; unknown positions are empty, all zero. */
	//~ Blueprint only; C++ calls TryGetCurrentSongPos.
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API FMidiSongPos GetCurrentSongPos(bool& bIsValid) const;

	/** The song position on the previous frame. Is Valid is false when no position was known then, such as before the song started; unknown positions are empty, all zero. */
	//~ Blueprint only; C++ calls TryGetPreviousSongPos.
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API FMidiSongPos GetPreviousSongPos(bool& bIsValid) const;

	/** Time from the beginning of the authored music content, including count-in/pickup bars. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetSecondsIncludingCountIn() const;

	/** Time from Bar 1 Beat 1 (the classic "start of the song"), excluding count-in/pickup. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetSecondsFromBarOne() const;

	/** Fractional total bars from the beginning, including count-in. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetBarsIncludingCountIn() const;

	/** Fractional total beats from the beginning, including count-in. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetBeatsIncludingCountIn() const;

	/**
	 * Get the current musical timestamp (Bar + Beat).
	 * Bar 1, Beat 1.0 is the beginning of the song after count-in.
	 */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API FMusicTimestamp GetCurrentTimestamp() const;

	// ---- Tempo & Time Signature ----

	/** Current tempo in MIDI quarter notes per minute. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetCurrentTempo() const;

	/** Current BPM in true beats (not quarter notes). */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetCurrentBeatsPerMinute() const;

	/** Current beats per second, accounting for tempo, time signature, and speed. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetCurrentBeatsPerSecond() const;

	/** Current bars per second, accounting for tempo, time signature, and speed. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetCurrentBarsPerSecond() const;

	/** Current playback speed multiplier from the source. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetCurrentClockAdvanceRate() const;

	/** Get the current time signature as numerator and denominator. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API void GetCurrentTimeSignature(int& OutNumerator, int& OutDenominator) const;

	// ---- Sections ----

	/** Name of the current song section (from MIDI section markers). */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API FString GetCurrentSectionName() const;

	/** Index of the current section in the section map. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API int32 GetCurrentSectionIndex() const;

	/** Start time of the current section in milliseconds. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetCurrentSectionStartMs() const;

	/** Length of the current section in milliseconds. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetCurrentSectionLengthMs() const;

	// ---- Beat/Bar Distance ----
	// All distance values are fractional: 0.0 = on the beat/bar, 0.5 = halfway to the next.

	/** Fractional distance past the most recent beat (0.0 = exactly on beat). */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetDistanceFromCurrentBeat() const;

	/** Fractional distance until the next beat (0.0 = exactly on next beat). */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetDistanceToNextBeat() const;

	/** Fractional distance to the closest beat (past or future), always <= 0.5. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetDistanceToClosestBeat() const;

	/** Fractional distance past the most recent bar (0.0 = exactly on bar). */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetDistanceFromCurrentBar() const;

	/** Fractional distance until the next bar. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetDistanceToNextBar() const;

	/** Fractional distance to the closest bar (past or future), always <= 0.5. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetDistanceToClosestBar() const;

	// ---- Deltas ----

	/** Fractional bars advanced this frame. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetDeltaBar() const;

	/** Fractional beats advanced this frame. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetDeltaBeat() const;

	// ---- Discontinuities ----

	/** Whether the source crossed a loop boundary this frame. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API bool LoopedThisFrame() const;

	/** Whether the source performed a non-contiguous time jump this frame. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API bool SeekedThisFrame() const;

	// ---- Loop Region ----

	/**
	 * The loop range the source is currently enforcing, as musical time. Whether the source can
	 * be told to loop is not asked here: the clock only observes, so set it on the source.
	 * Not Blueprint-exposed: that needs a noexport mirror for TRange, and nothing needs one yet.
	 * @return unset if the source does not have a loop region set.
	 */
	UE_API TOptional<Harmonix::FMusicTimeRange> GetLoopRegion() const;

	// ---- Song Map Delegation ----

	/** Get the song maps from the bound source, for time<->beat conversions. */
	UE_API const ISongMapEvaluator* GetSongMaps() const;

	// ---- Song Data ----

	/** Total length of the song in milliseconds. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetSongLengthMs() const;

	/** Remaining time until the end of the song in milliseconds. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API float GetSongRemainingMs() const;

	// ---- Spatial ----

	/** Get the world-space location of the audio source, if available. */
	UFUNCTION(BlueprintPure, Category = "MusicClock")
	UE_API TOptional<FVector> TryGetAudioSourceLocation() const;

	// ---- Events ----

	UPROPERTY(BlueprintAssignable, Category = "MusicClock")
	FMusicClockBeatEvent BeatEvent;

	UPROPERTY(BlueprintAssignable, Category = "MusicClock")
	FMusicClockBarEvent BarEvent;

	UPROPERTY(BlueprintAssignable, Category = "MusicClock")
	FMusicClockSectionEvent SectionEvent;

	UPROPERTY(BlueprintAssignable, Category = "MusicClock")
	FMusicClockPlayStateEvent PlayStateEvent;
	
	/** Broadcast on a seek or loop with the position before the jump (PreviousPos) and after it (NewPos). PreviousPos is FMidiSongPos::NoSongPos when there was none. */
	UPROPERTY(BlueprintAssignable, Category = "MusicClock")
	FMusicClockTimeDiscontinuityEvent MusicTimeDiscontinuityEvent;

#if !UE_BUILD_SHIPPING
	UE_API FString GetDisplayName() const;
#endif

protected:

	TArray<TUniquePtr<FMusicTimer>> ActiveTimers;  // Current Timers being processed
	TArray<TUniquePtr<FMusicTimer>> PendingTimers; // New timers added during execution

	static UE_API std::atomic<uint64> NextTimerId;
	uint64 GetUniqueTimerId() { return ++NextTimerId; }

	UE_API void UpdateTimers(const FMidiSongPos& SongPos);

	/** Find a timer by handle, pending before active. Null if the handle matches neither. */
	UE_API FMusicTimer* FindTimer(const FMusicTimerHandle& Handle);

	/** Broadcast the discontinuity event if the position jumped this frame. */
	UE_API void BroadcastTimeDiscontinuities();

	/** Weak reference to the source UObject. Does not prevent GC. */
	TWeakObjectPtr<UObject> SourceObject;

	/** Cached interface pointer — valid only when SourceObject is valid. */
	IMusicSource* SourceInterfaceCache = nullptr;

	/** Get the source if still alive, or nullptr. */
	IMusicSource* GetValidSource() const;
	TOptional<FMidiSongPos> CurrentPos;
	TOptional<FMidiSongPos> PrevPos;

	float DeltaBarF = 0.f;
	float DeltaBeatF = 0.f;

	float Tempo = 0.f;
	int32 TimeSignatureNum = 0;
	int32 TimeSignatureDenom = 0;
	float CurrentBeatsPerSecondCached = 0.f;
	float CurrentBarsPerSecondCached = 0.f;
	float ClockAdvanceRate = 1.f;

	// Event broadcasting state
	// The bar and beat last broadcast. Unset until the first broadcast, and after a reset.
	struct FBroadcastBarBeat
	{
		int32 Bar = 0;
		int32 Beat = 0;
	};
	TOptional<FBroadcastBarBeat> LastBroadcastBarBeat;
	FSongSection LastBroadcastSection;

	uint64 LastUpdateFrame = 0;
	uint64 LastBroadcastFrame = 0;

	EMusicClockState CachedClockState = EMusicClockState::Stopped;

	bool bPlayStateChangedThisFrame = false;
	bool bLoopedThisFrame = false;
	bool bSeekedThisFrame = false;

	// ---- Calibration Offset ----

	// Real (wall-clock) milliseconds, not song time.
	float RealTimeOffsetMs = 0.f;

	/**
	 * Whether the source has looped at least once since binding (reset on seek).
	 * Gates negative-offset loop wrapping: on the first pass a negative offset
	 * stays before the song start instead of wrapping to the loop end.
	 */
	bool bSourceHasLooped = false;

	// An anchored offset clock's counts at its last lookup, so a lagged clock flags a seek or loop when it reaches one.
	TOptional<HarmonixMetasound::Analysis::FJumpCounts> LastOffsetJumpCounts;

	/**
	 * The song position RealTimeOffsetMs of real time from the source's current position, ParentPos, with loop wrapping.
	 * AnchoredSongSecondsAcrossOffset, when set, is how much song time passes across that real-time offset, read off the
	 * anchors; without it the real-time offset is added as song time, which is exact only at speed 1.
	 * Sets bOutLooped if the offset position crossed a loop boundary this frame.
	 */
	UE_API TOptional<FMidiSongPos> ComputeSongPosAtRealTimeOffset(const IMusicSource* Source, const FMidiSongPos& ParentPos,
		TOptional<double> AnchoredSongSecondsAcrossOffset, bool& bOutLooped) const;

	/** Update cached tempo, time signature, and derived rates when the song position changes. */
	UE_API void UpdatePlaybackRate(const FMidiSongPos& SongPos, float InClockAdvanceRate);

	/** Clear tempo, time signature, and derived rates to what a clock with no position reports. */
	UE_API void ClearPlaybackRate();

	/** Clear position, deltas, tempo, time signature, rates, and loop/seek tracking to what a stopped clock reports. */
	UE_API void ResetPlayback();

	/** Broadcast beat, bar, and section events if thresholds were crossed this frame. */
	UE_API void BroadcastSongPosChanges();
};

#undef UE_API
