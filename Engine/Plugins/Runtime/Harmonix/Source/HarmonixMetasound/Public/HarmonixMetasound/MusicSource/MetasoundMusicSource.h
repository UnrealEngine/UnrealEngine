// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Harmonix/LocalMinimumMagnitudeTracker.h"
#include "HarmonixMetasound/MusicSource/MusicSource.h"
#include "HarmonixMetasound/Subsystems/MidiClockUpdateSubsystem.h"
#include "HarmonixMetasound/Analysis/MidiClockSongPos.h"
#include "MetasoundGeneratorHandle.h"
#include "MetasoundSampleCounter.h"
#include "UObject/StrongObjectPtr.h"

#include "MetasoundMusicSource.generated.h"

struct FMusicClockHistoryDebugLog;

// The seeks and loops a time lies past, kept to tell whether one lies between it and a later time.
struct FMetasoundMusicSourceJumps
{
	HarmonixMetasound::Analysis::FJumpCounts Counts;
	// See FAnchoredSongTime::LoopPass.
	uint32 LoopPass = 0;
	// The loop region LoopPass was counted under.
	int32 FirstTickInLoop = 0;
	int32 LoopLengthTicks = 0;

	// Not equal rather than greater, so it holds across uint32 wrap.
	bool SeekedSince(const FMetasoundMusicSourceJumps& Earlier) const
	{
		return Counts.Seek != Earlier.Counts.Seek;
	}

	// By pass under the same loop region, else by the count alone, as a new region moves the pass without a wrap.
	bool LoopedSince(const FMetasoundMusicSourceJumps& Earlier) const
	{
		if (FirstTickInLoop == Earlier.FirstTickInLoop && LoopLengthTicks == Earlier.LoopLengthTicks)
		{
			// Forward only: an anchor correction can pull a projection back before the loop end, which is no loop.
			// The difference is signed so it holds across uint32 wrap.
			return static_cast<int32>(LoopPass - Earlier.LoopPass) > 0;
		}
		return Counts.Loop != Earlier.Counts.Loop;
	}
};

// The song as UMetasoundMusicSource reports it at one time.
struct FMetasoundMusicSourceTime
{
	// The position the source would report at that time, wrapped into its loop.
	FMidiSongPos SongPos;
	HarmonixMetasound::EMusicPlayerTransportState TransportState = HarmonixMetasound::EMusicPlayerTransportState::Invalid;
	FMetasoundMusicSourceJumps Jumps;
};

#define UE_API HARMONIXMETASOUND_API

class UAudioComponent;

namespace HarmonixMetasound::Analysis
{
	struct FSongMapChain;
}

namespace Metasound
{
	class FMetasoundGenerator;
}

/**
 * A music source driven by a Metasound's MIDI clock output.
 *
 * Connects to a Metasound via UAudioComponent, reads the MIDI clock
 * history ring buffer produced by the audio render thread, and smooths
 * it into a game-thread-rate position suitable for gameplay.
 *
 * Produces a single time stream: the smoothed audio render position.
 *
 * State is derived from the Metasound's actual transport state, not from
 * explicit Start/Stop calls. If the AudioComponent starts playing externally,
 * the source detects it and reports Running. Transport & Loop control methods
 * are no-op.
 *
 * Reports Preparing when connected to an AudioComponent but the generator
 * is not yet attached or no clock history is available.
 */
UCLASS(MinimalAPI, BlueprintType)
class UMetasoundMusicSource : public UObject, public IMusicSource
{
	GENERATED_BODY()

public:

	UE_API virtual void BeginDestroy() override;

	/**
	 * Connect to a Metasound on an audio component.
	 *
	 * @param InAudioComponent   The audio component playing a MetaSound.
	 * @param OutputPinName      The name of the MIDI Clock output pin on the MetaSound.
	 * @return true if connection was initiated (may complete asynchronously).
	 */
	UE_API bool ConnectToAudioComponent(
		UAudioComponent* InAudioComponent,
		FName OutputPinName = "MIDI Clock");

	/** Disconnect from the Metasound and release all handles. */
	UE_API void Disconnect();

	DECLARE_MULTICAST_DELEGATE(FOnGeneratorConnection);

	/** Fired when the Metasound generator attaches. */
	FOnGeneratorConnection OnConnected;

	/** Fired when the Metasound generator detaches. */
	FOnGeneratorConnection OnDisconnected;

	// ---- IMusicSource ----

	virtual void Start() override;
	virtual void Pause() override;
	virtual void Continue() override;
	virtual void Stop() override;

	virtual Harmonix::ESourceState GetSourceState() const override;
	virtual Harmonix::ESourceEvent GetLatestSourceEvent() const override;

	virtual const TOptional<FMidiSongPos>& TryGetCurrentSongPos() const override;
	virtual const TOptional<FMidiSongPos>& TryGetCurrentRawSongPos() const override;
	virtual const TOptional<FMidiSongPos>& TryGetPreviousSongPos() const override;
	virtual const ISongMapEvaluator* GetCurrentSongMapEvaluator() const override;
	virtual float GetCurrentSpeed() const override;

	virtual bool LoopedThisFrame() const override;
	virtual bool SeekedThisFrame() const override;

	virtual TOptional<Harmonix::FMusicTimeRange> GetLoopRegion() const override;
	virtual void SetLoopRegion(int32 StartBar, int32 NumBars) override;

	virtual TOptional<FVector> TryGetAudioSourceLocation() const override;

	virtual void Update() override;

#if !UE_BUILD_SHIPPING
	virtual FString GetDisplayName() const override;
#endif

	// ---- Anchored time ----

	// The song as this source reports it at a real time plus OffsetSeconds. Unset before the first anchor.
	UE_API TOptional<FMetasoundMusicSourceTime> GetSongTimeAtPlatformTime(double PlatformTimeSeconds, double OffsetSeconds = 0.0) const;

private:
	// ---- Connection State ----

	FName MetasoundOutputName;
	TWeakObjectPtr<UAudioComponent> AudioComponentToWatch;
	TStrongObjectPtr<UMetasoundGeneratorHandle> CurrentGeneratorHandle;
	TWeakPtr<Metasound::FMetasoundGenerator> UnderlyingGenerator;

	Metasound::Frontend::FAnalyzerAddress MidiSongPosAnalyzerAddress;

	FDelegateHandle GeneratorAttachedCallbackHandle;
	FDelegateHandle GeneratorDetachedCallbackHandle;
	FDelegateHandle GeneratorIOUpdatedCallbackHandle;
	FDelegateHandle GraphChangedCallbackHandle;

	// ---- Clock History (read from audio thread) ----

	UMidiClockUpdateSubsystem::FClockHistoryPtr ClockHistory;
	HarmonixMetasound::Analysis::FMidiClockSongPositionHistory::FReadCursor SmoothedClockHistoryCursor;
	TSharedPtr<const HarmonixMetasound::Analysis::FSongMapChain> CurrentMapChain;

	// ---- Smoothing / PLL State ----

	struct FSmoothedClockState
	{
		float TempoMapMs = 0.f;
		float TempoMapTick = 0.f;
		float LocalTick = 0.f;
	};

	FSmoothedClockState SmoothedState;

	/** Unset until the first RefreshFromHistory() anchors the render position to the wall clock. */
	TOptional<double> RenderStartWallClockTimeSeconds;
	double LastRefreshWallClockTimeSeconds = 0.0;
	double DeltaSecondsBetweenRefreshes = 0.0;
	Metasound::FSampleCount RenderStartSampleCount {0};

	static const int kFramesOfErrorHistory = 10;
	FLocalMinimumMagnitudeTracker<double, kFramesOfErrorHistory> ErrorTracker;
	double SyncSpeed = 1.0;

	float RenderSmoothingLagSeconds = 0.030f;

	// ---- Position State ----

	TOptional<FMidiSongPos> CurrentPos;
	TOptional<FMidiSongPos> PrevPos;

	/** The audio renderer's position as read from the history ring, before smoothing. */
	TOptional<FMidiSongPos> RawPos;

	// Created on first use, and only when WITH_MUSIC_CLOCK_HISTORY_DEBUG is on.
	TSharedPtr<FMusicClockHistoryDebugLog> HistoryDebugLog;

	float Speed = 1.f;
	int32 LastTickSeen = 0;

	/** Cached source state, derived from clock history transport each frame. */
	Harmonix::ESourceState CachedSourceState = Harmonix::ESourceState::Stopped;

	bool bSeekDetected = false;
	bool bLoopDetected = false;
	// The jumps at the last anchored refresh. Unset until one is read, so attaching is neither a seek nor a loop.
	TOptional<FMetasoundMusicSourceJumps> LastJumps;

	// ---- Internal Methods ----

	/** Try to create a generator handle and wire up analyzer callbacks for the watched audio component. */
	UE_API bool AttemptToConnect(UAudioComponent* InAudioComponent);

	/** Remove all generator handle callbacks. */
	UE_API void DetachAllCallbacks();

	// Generator lifecycle callbacks
	void OnGeneratorAttached();
	void OnGeneratorDetached();
	void OnGraphSet();
	void OnGeneratorIOUpdatedWithChanges(const TArray<Metasound::FVertexInterfaceChange>& VertexInterfaceChanges);

	/** Set (or clear) the shared clock history ring buffer used for position smoothing. */
	UE_API void SetClockHistory(const UMidiClockUpdateSubsystem::FClockHistoryPtr& NewHistory);

	// Lets automation attach a hand-built clock history.
	friend struct FMetasoundMusicSourceTestAccess;

	/** At as this source reports it. Needs CurrentMapChain's maps. */
	UE_API FMetasoundMusicSourceTime ToSourceTime(const HarmonixMetasound::Analysis::FAnchoredSongTime& At) const;

	/** The position at At, wrapped into the loop. Needs CurrentMapChain's maps. */
	UE_API FMidiSongPos SongPosAt(const HarmonixMetasound::Analysis::FAnchoredSongTime& At) const;

	/** Read the latest position from the clock history ring and apply PLL smoothing. */
	UE_API void RefreshFromHistory();

	/** Apply the smoothed tick to CurrentPos for non-offset (normal or looping) playback. */
	UE_API void UpdateSmoothedPosition(float SmoothedTick, float SmoothedTempoMapTick);

	/** Apply the smoothed tick to CurrentPos for offset clock playback (clock tick != tempo map tick). */
	UE_API void UpdateSmoothedPositionForOffsetClock(float SmoothedTick, float SmoothedTempoMapTick);

	/** Song position with loop wrapping or monotonic advancement. bInferJumps false skips seek and loop detection. */
	UE_API FMidiSongPos CalculateSongPosForLoopingOrMonotonic(const HarmonixMetasound::Analysis::FSongMapChain& MapChain, float AbsoluteMs,
		float& InOutPositionTick, bool& OutSeekDetected, bool& OutLoopDetected, bool bInferJumps = true) const;

	/** Song position for an offset clock, ticks shifted from the tempo map. bInferJumps false skips seek detection. */
	UE_API FMidiSongPos CalculateSongPosForOffsetClock(const ISongMapEvaluator& Maps, float PositionMs, float ClockTickOffset,
		float& InOutPositionTick, bool& OutSeekDetected, bool bInferJumps = true) const;

	/** Detect a seek by comparing actual tick delta to expected delta based on tempo and frame time. */
	UE_API bool CheckForSeek(float FirstTick, float NextTick, float CurrentTempo, int32 TicksPerQuarter) const;

	struct FSmoothedTick
	{
		float LocalTick = 0.f;
		float TempoMapTick = 0.f;
	};

	/** Interpolate the clock history ring buffer to find the smoothed tick at the expected render position. Unset when the history can't answer yet. */
	UE_API TOptional<FSmoothedTick> CalculateSmoothedTick(
		Metasound::FSampleCount ExpectedRenderPosSampleCount,
		Metasound::FSampleCount LastRenderPosSampleCount,
		HarmonixMetasound::Analysis::FMidiClockSongPositionHistory::FReadCursor& ReadCursor,
		float LookBehindSeconds);
};

#undef UE_API
