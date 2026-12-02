// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

// Defines WITH_MUSIC_CLOCK_HISTORY_DEBUG, the switch for this whole feature.
#include "HarmonixMetasound/Analysis/MidiClockSongPos.h"

#if WITH_MUSIC_CLOCK_HISTORY_DEBUG

#include "Containers/StaticArray.h"
#include "Harmonix/MusicalTimebase.h"
#include "HarmonixMidi/MidiSongPos.h"

// Debug capture of the clock history, dumped to CSV when au.MusicClockComponent.LogHistory is set.
struct FMusicClockHistoryDebugLog
{
	struct FDebugTime
	{
		double PlatformTime; // seconds, since launch, actually
		float Timelines[(int32)(ECalibratedMusicTimebase::Count)]; // also  seconds, one for each timeline.
		double SampleCountSeconds; // most recent history entry's SampleCount / SampleRate - no extrapolation.
		double SampleCountSecondsPlatformTime; // wall-clock time (since launch) when that SampleCount was stamped on the audio thread.
	};

	struct FDebugSampleTime
	{
		double SampleCountSeconds;             // SampleCount / SampleRate for one history entry.
		double SampleCountSecondsPlatformTime; // raw block stamp (since launch), shared by every entry of a block.
		double EntryStampSeconds;              // that stamp moved forward to this entry's own position in the block - what anchors are built from.
		double UpToTickSeconds;                // UpToTick (song position, loops/seeks) converted through the tempo map.
		bool LastInBlock;                      // true if this entry was the final push in its audio block.
		double Residue;                        // running drift of (SampleCount-derived seconds) vs PlatformTime - meaningful only when LastInBlock.
		bool Anchor;                           // true if this entry is an anchor.
		double AnchorPlatformTime;             // final, back projected anchor time; 0 when not an anchor.
		double AnchorSeedTime;                 // anchor time as first seeded, before the correction landed; 0 when not an anchor.
		bool Discontinuous;                    // true when the anchor before this one must not be lerped with it.
		float Speed;                           // playback speed at this entry. A change here forces an anchor.
		float Tempo;                           // BPM at this entry. A change here should force NO anchor.
		HarmonixMetasound::EMusicPlayerTransportState TransportState; // kept as the enum; the name is resolved once, at write time.
		bool HarvestGap;                       // true on the first entry after entries were lost, so a hole in the trace is visible rather than inferred.
	};

	// Frames, not seconds, so the span depends on frame rate: 8000 covers 133 s at 60 Hz and 67 s at 120 Hz.
	// A 32 bar jam loop is around 64 s, so this holds a whole loop either way.
	static constexpr int DebugTimesCount = 8000;
	// Only an allocation hint; the array grows past it. Audio thread entries outnumber frames,
	// since a block can write several.
	static constexpr int DebugSampleTimesReserve = 64000;
	static constexpr float kCaptureStartBeats = 0.0f; // start as soon as time begins advancing.

	TArray<FDebugTime> DebugTimes;
	TArray<FDebugSampleTime> DebugSampleTimes;
	bool bCaptureStarted = false; // flips true once raw audio beats exceed kCaptureStartBeats; stays true.

	// Tracks the previous frame's au.MusicClockComponent.LogHistory CVar value so we can detect a false->true edge and
	// clear the capture buffers for a fresh capture.
	bool bPrevLogHistoryCVar = false;

	// Serial of the latest history entry we harvested. Used to dedup across harvests - platform times can repeat within
	// a block, but serials are monotonic and unique per ring write.
	uint32 LastHarvestedSerial = 0;
	bool bHasHarvested = false;

	// Two sources can report the same display name, so the filenames need something that actually differs.
	// Game thread only, so a plain counter is enough.
	static inline int32 NextInstanceId = 0;
	int32 InstanceId = NextInstanceId++;

	// Which world this capture's clock belongs to - PIE runs the server and each client in one process,
	// so the same sound shows up more than once. Set on every Capture.
	FString NetRole;

	// Which analyzed clock output this history belongs to. One sound can drive several,
	// and they all report the same display name, so this is what tells them apart.
	FString ClockVertex;

	// Integrity of the harvest itself, reset per capture. The ring is read unlocked,
	// and the audio thread can lap a stalled game thread. Neither is a clock fault, but both hole the trace.
	int32 HarvestGapCount = 0;   // times the writer lapped us between harvests
	uint32 LostEntryCount = 0;   // entries those laps cost
	int32 LappedReadCount = 0;   // slots the writer had moved past by the time we copied them

	// Residue reconstruction, carried across harvests so the trace is continuous.
	double AccumulatedResidue = 0.0;
	bool bHavePrevEndBlock = false;
	Metasound::FSampleCount PrevEndBlockSampleCount = 0;
	double PrevEndBlockPlatformTime = 0.0;

	// Several MB of reserve, so it waits for the capture to be armed rather than for every source.

	// Writes both CSVs. bCompleted only changes the wording of the log line.
	void WriteTraces(const FString& DisplayName, bool bCompleted);

	void Capture(
		bool bHadUsableHistory,
		const HarmonixMetasound::Analysis::FMidiClockSongPositionHistory& History,
		const TStaticArray<TOptional<FMidiSongPos>, (int32)ECalibratedMusicTimebase::Count>& SongPositions,
		const HarmonixMetasound::Analysis::FSongMapChain* MapChain,
		const FString& DisplayName,
		const UObject* WorldContext,
		const FString& InClockVertex);
};

#endif // WITH_MUSIC_CLOCK_HISTORY_DEBUG
