// Copyright Epic Games, Inc. All Rights Reserved.

#include "MusicClockHistoryDebugLog.h"

#if WITH_MUSIC_CLOCK_HISTORY_DEBUG

#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Engine/World.h"
#include "UObject/Package.h"

DEFINE_LOG_CATEGORY_STATIC(LogMusicClockHistoryDebug, Log, All)

namespace MusicClockHistoryDebugLog
{
	bool LogHistory = false;

	// Some log viewers show their own timestamp rather than the engine's, so the time goes in the message text too.
	// Local time, to match a wall clock.
	FString NowText()
	{
		return FDateTime::Now().ToString(TEXT("%H:%M:%S"));
	}

	// Which world an object belongs to. PIE runs the server and every client in one process,
	// so one sound produces a clock per world and a capture has to say which it recorded.
	FString NetRoleName(const UObject* WorldContext)
	{
		const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
		if (World == nullptr)
		{
			return TEXT("NoWorld");
		}

		// PIE numbers its worlds, so two clients stay distinguishable.
		// Outside PIE the id comes back as INDEX_NONE and the suffix is dropped.
		FString Instance;
		if (const UPackage* Package = World->GetOutermost())
		{
			const int32 PieInstanceId = Package->GetPIEInstanceID();
			if (PieInstanceId != INDEX_NONE)
			{
				Instance = FString::FromInt(PieInstanceId);
			}
		}

		switch (World->GetNetMode())
		{
		case NM_Standalone:      return FString::Printf(TEXT("Standalone%s"), *Instance);
		case NM_DedicatedServer: return FString::Printf(TEXT("Server%s"), *Instance);
		case NM_ListenServer:    return FString::Printf(TEXT("ListenServer%s"), *Instance);
		case NM_Client:          return FString::Printf(TEXT("Client%s"), *Instance);
		default:                 return FString::Printf(TEXT("Net%s"), *Instance);
		}
	}

	// Reports on the console thread, so you get a line the moment you type the command.
	// The per clock "armed" lines only appear once a clock updates.
	void OnLogHistoryChanged(IConsoleVariable* Variable)
	{
		if (Variable->GetBool())
		{
			UE_LOGF(LogMusicClockHistoryDebug, Log,
				"[%ls] LogHistory enabled. Each running music clock arms on its next update; if no "
				"'Capture armed' line follows, no clock is running.", *NowText());
		}
		else
		{
			UE_LOGF(LogMusicClockHistoryDebug, Log, "[%ls] LogHistory disabled.", *NowText());
		}
	}

	FAutoConsoleVariableRef CVarLogHistory(
		TEXT("au.MusicClockComponent.LogHistory"),
		LogHistory,
		TEXT("When true, capture clock history to MusicClockTrace_<clock>_<role>_<n>.csv and MusicClockSampleTrace_<clock>_<role>_<n>.csv under the project Saved dir, one pair per clock. After a capture writes its CSVs, harvesting stops; set false then true again to start a fresh capture."),
		FConsoleVariableDelegate::CreateStatic(&OnLogHistoryChanged),
		ECVF_Cheat);
}

void FMusicClockHistoryDebugLog::WriteTraces(const FString& DisplayName, bool bCompleted)
{
	const FString& Name = DisplayName;

	const double FrameSpanSeconds = DebugTimes.Num() > 1
		? DebugTimes.Last().PlatformTime - DebugTimes[0].PlatformTime
		: 0.0;
	const double SampleSpanSeconds = DebugSampleTimes.Num() > 1
		? DebugSampleTimes.Last().SampleCountSecondsPlatformTime - DebugSampleTimes[0].SampleCountSecondsPlatformTime
		: 0.0;
	// How far each anchor's seed moved once its window closed, the only visible artifact of seeding.
	// Discontinuous anchors are excluded: their seed is a raw stamp.
	int32 NumAnchors = 0;
	int32 NumCorrections = 0;
	double TotalCorrection = 0.0;
	double WorstCorrection = 0.0;
	for (const FDebugSampleTime& S : DebugSampleTimes)
	{
		NumAnchors += S.Anchor ? 1 : 0;
		if (S.Anchor && !S.Discontinuous)
		{
			const double Correction = FMath::Abs(S.AnchorPlatformTime - S.AnchorSeedTime);
			++NumCorrections;
			TotalCorrection += Correction;
			WorstCorrection = FMath::Max(WorstCorrection, Correction);
		}
	}
	const double MeanCorrectionMs = NumCorrections > 0 ? TotalCorrection * 1000.0 / NumCorrections : 0.0;
	UE_LOGF(LogMusicClockHistoryDebug, Log,
		"[%ls] %ls for %ls (%ls) [%d] on %ls: %d frames over %.2f s, %d history entries over %.2f s, "
		"%d anchors, seed correction mean %.2f ms worst %.2f ms over %d.",
		*MusicClockHistoryDebugLog::NowText(),
		bCompleted ? TEXT("Capture complete") : TEXT("Capture flushed early"),
		*DisplayName, *NetRole, InstanceId, *ClockVertex, DebugTimes.Num(), FrameSpanSeconds,
		DebugSampleTimes.Num(), SampleSpanSeconds, NumAnchors,
		MeanCorrectionMs, WorstCorrection * 1000.0, NumCorrections);

	// Loud, because every other number above was computed from a trace with holes in it.
	if (HarvestGapCount > 0 || TornReadCount > 0)
	{
		UE_LOGF(LogMusicClockHistoryDebug, Warning,
			"[%ls] Trace for %ls (%ls) [%d] is incomplete: the audio thread lapped the "
			"harvest %d time(s) costing %u entries, and %d slot(s) were overwritten while "
			"being read. The clock itself was unaffected - this is the recording, not the clock.",
			*MusicClockHistoryDebugLog::NowText(), *DisplayName, *NetRole, InstanceId,
			HarvestGapCount, LostEntryCount, TornReadCount);
	}

	TArray<FString> Lines;
	Lines.Reserve(DebugTimes.Num() + 1);
	Lines.Add(TEXT("PlatformTime,RawAudio,Audio,Video,Experienced"));
	// Drop the final sample - when capturing during a jam,
	// the last row can be many seconds after the previous one (likely a stall or pause artifact).
	for (int32 i = 0; i + 1 < DebugTimes.Num(); ++i)
	{
		const FDebugTime& S = DebugTimes[i];
		Lines.Add(FString::Printf(TEXT("%.6f,%.6f,%.6f,%.6f,%.6f"),
			S.PlatformTime, S.Timelines[3], S.Timelines[0], S.Timelines[2], S.Timelines[1]));
	}
	const FString SafeName = FPaths::MakeValidFileName(Name, TEXT('_'));
	const FString SafeRole = FPaths::MakeValidFileName(NetRole, TEXT('_'));
	const FString Path = FPaths::ProjectSavedDir()
		/ FString::Printf(TEXT("MusicClockTrace_%s_%s_%d.csv"), *SafeName, *SafeRole, InstanceId);
	if (!FFileHelper::SaveStringArrayToFile(Lines, *Path))
	{
		UE_LOGF(LogMusicClockHistoryDebug, Warning, "Could not write trace for %ls: %ls", *Name, *Path);
		return;
	}
	UE_LOGF(LogMusicClockHistoryDebug, Log, "Wrote trace for %ls: %ls", *Name, *Path);

	TArray<FString> SampleLines;
	SampleLines.Reserve(DebugSampleTimes.Num() + 1);
	SampleLines.Add(TEXT("SampleCountSeconds,SampleCountSecondsPlatformTime,EntryStamp,UpToTickSeconds,LastInBlock,Residue,Anchor,AnchorPlatformTime,AnchorSeedTime,Discontinuous,Speed,Tempo,TransportState,HarvestGap"));
	for (const FDebugSampleTime& S : DebugSampleTimes)
	{
		SampleLines.Add(FString::Printf(TEXT("%.6f,%.6f,%.6f,%.6f,%d,%.6f,%d,%.6f,%.6f,%d,%.4f,%.4f,%s,%d"),
			S.SampleCountSeconds, S.SampleCountSecondsPlatformTime, S.EntryStampSeconds, S.UpToTickSeconds, S.LastInBlock ? 1 : 0, S.Residue, S.Anchor ? 1 : 0,
			S.AnchorPlatformTime, S.AnchorSeedTime, S.Discontinuous ? 1 : 0,
			S.Speed, S.Tempo, *HarmonixMetasound::MusicPlayerTransportStateToString(S.TransportState),
			S.HarvestGap ? 1 : 0));
	}
	const FString SamplePath = FPaths::ProjectSavedDir()
		/ FString::Printf(TEXT("MusicClockSampleTrace_%s_%s_%d.csv"), *SafeName, *SafeRole, InstanceId);
	if (!FFileHelper::SaveStringArrayToFile(SampleLines, *SamplePath))
	{
		UE_LOGF(LogMusicClockHistoryDebug, Warning, "Could not write sample trace for %ls: %ls", *Name, *SamplePath);
		return;
	}
	UE_LOGF(LogMusicClockHistoryDebug, Log, "Wrote sample trace for %ls: %ls (%d entries)", *Name, *SamplePath, DebugSampleTimes.Num());
}

void FMusicClockHistoryDebugLog::Capture(
	bool bHadUsableHistory,
	const HarmonixMetasound::Analysis::FMidiClockSongPositionHistory& History,
	const TStaticArray<FMidiSongPos, (int32)ECalibratedMusicTimebase::Count>& SongPositions,
	const HarmonixMetasound::Analysis::FSongMapChain* MapChain,
	const FString& DisplayName,
	const UObject* WorldContext,
	const FString& InClockVertex)
{
	NetRole = MusicClockHistoryDebugLog::NetRoleName(WorldContext);
	ClockVertex = InClockVertex;

	// Edge-detect the LogHistory CVar. A false->true transition clears the buffers for a fresh trace;
	// a completed capture leaves DebugTimes full.
	const bool bLogHistoryNow = MusicClockHistoryDebugLog::LogHistory;
	if (bLogHistoryNow && !bPrevLogHistoryCVar)
	{
		DebugTimes.Reset();
		DebugSampleTimes.Reset();
		DebugTimes.Reserve(DebugTimesCount);
		DebugSampleTimes.Reserve(DebugSampleTimesReserve);
		bCaptureStarted = false;
		bHasHarvested = false;
		HarvestGapCount = 0;
		LostEntryCount = 0;
		TornReadCount = 0;
		// Residue is cumulative, so a new trace starts it from zero rather than from where the last one left off.
		AccumulatedResidue = 0.0;
		bHavePrevEndBlock = false;
		PrevEndBlockSampleCount = 0;
		PrevEndBlockPlatformTime = 0.0;
		UE_LOGF(LogMusicClockHistoryDebug, Log,
			"[%ls] Capture armed for %ls (%ls) [%d] on %ls. Waiting for playback to pass %.2f beats, then recording %d frames.",
			*MusicClockHistoryDebugLog::NowText(), *DisplayName, *NetRole, InstanceId, *ClockVertex, kCaptureStartBeats, DebugTimesCount);
	}
	else if (!bLogHistoryNow && bPrevLogHistoryCVar)
	{
		// Stopping early still writes what was captured, so a run you cut short is usable.
		if (DebugTimes.Num() > 0 && DebugTimes.Num() < DebugTimesCount)
		{
			UE_LOGF(LogMusicClockHistoryDebug, Log,
				"[%ls] Capture stopped for %ls (%ls) [%d] at %d of %d frames. Writing what was captured.",
				*MusicClockHistoryDebugLog::NowText(), *DisplayName, *NetRole, InstanceId, DebugTimes.Num(), DebugTimesCount);
			WriteTraces(DisplayName, /*bCompleted*/ false);
		}
		else
		{
			UE_LOGF(LogMusicClockHistoryDebug, Log,
				"[%ls] Capture stopped for %ls (%ls) [%d] with nothing recorded.",
				*MusicClockHistoryDebugLog::NowText(), *DisplayName, *NetRole, InstanceId);
		}
	}
	bPrevLogHistoryCVar = bLogHistoryNow;

	if (bHadUsableHistory && !bCaptureStarted &&
		SongPositions[(int32)ECalibratedMusicTimebase::RawAudioRenderTime].BeatsIncludingCountIn > kCaptureStartBeats)
	{
		bCaptureStarted = true;
		if (bLogHistoryNow)
		{
			UE_LOGF(LogMusicClockHistoryDebug, Log, "[%ls] Capture started for %ls (%ls) [%d].",
				*MusicClockHistoryDebugLog::NowText(), *DisplayName, *NetRole, InstanceId);
		}
	}
	if (bLogHistoryNow && bHadUsableHistory && bCaptureStarted && DebugTimes.Num() < DebugTimesCount)
	{
		FDebugTime DebugTime;
		DebugTime.PlatformTime = FPlatformTime::Seconds() - GStartTime; // or ms?  We can see.   Mks is always good.
		for (ECalibratedMusicTimebase Timebase : TEnumRange<ECalibratedMusicTimebase>())
		{
			const int32 TimebaseIndex = static_cast<int32>(Timebase);
			DebugTime.Timelines[TimebaseIndex] = SongPositions[TimebaseIndex].SecondsIncludingCountIn;
		}

		DebugTime.SampleCountSeconds = 0.0;
		DebugTime.SampleCountSecondsPlatformTime = 0.0;
		if (History.SampleRate > 0)
		{
			const auto LastEntry = History.Positions.GetEntryUnlocked(History.Positions.GetLastWriteIndex());
			DebugTime.SampleCountSeconds = (double)LastEntry.Item->SampleCount / (double)History.SampleRate;
			DebugTime.SampleCountSecondsPlatformTime = LastEntry.Item->DebugPlatformTime - GStartTime;
		}

		const FString& Name = DisplayName;

		DebugTimes.Push(DebugTime);

		// Harvest entries the audio thread produced since our last visit, back to the second anchor.
		// The newest anchor is still being refined; dedup is by SerialNumber.
		if (History.SampleRate > 0)
		{
			// Serials already harvested are skipped; the second anchor back ends this round.
			uint32 HarvestMax = 0;
			bool bFoundAnchor = false;

			int32 SlotsRemaining = History.Positions.NumWrittenSlots();
			int32 Index = History.Positions.GetLastWriteIndex();
			int32 OldestInRangeIndex = -1;
			int32 AnchorsSeen = 0;

			// Single backward sweep: find the second anchor back, then walk back until we cross the old tail.
			// Track the oldest index for the forward sweep.
			while (SlotsRemaining-- > 0)
			{
				const auto Entry = History.Positions.GetEntryUnlocked(Index);
				if (bHasHarvested && Entry.Serial <= LastHarvestedSerial)
				{
					break;
				}
				if (bFoundAnchor)
				{
					// Past the anchor, walking older.
					OldestInRangeIndex = Index;
				}
				else if (Entry.Item->IsAnchor() && ++AnchorsSeen >= 2)
				{
					// The newest anchor is still being refined; this one is final.
					HarvestMax = Entry.Serial;
					bFoundAnchor = true;
					OldestInRangeIndex = Index;
				}

				if (Entry.Item->bDiscontinuous)
				{
					// Nothing older belongs to this timeline, so never harvest across it.
					break;
				}
				History.Positions.DecrementIndex(Index);
			}

			// Forward sweep: walk chronologically from the oldest in-range entry up to the anchor,
			// appending directly to DebugSampleTimes (no temp array, no reverse).
			if (bFoundAnchor)
			{
				// Start at the oldest entry the sweep reached,
				// so an early break harvests only what the ring actually still holds.
				const uint32 OldestSerial = History.Positions.GetEntryUnlocked(OldestInRangeIndex).Serial;

				// The sweep is bounded by the ring, so more writes than that since the last harvest lapped us. Mark it,
				// or the trace shows a silent jump.
				bool bPendingHarvestGap = false;
				if (bHasHarvested && OldestSerial > LastHarvestedSerial + 1)
				{
					LostEntryCount += OldestSerial - LastHarvestedSerial - 1;
					++HarvestGapCount;
					bPendingHarvestGap = true;
				}

				int32 ForwardIndex = OldestInRangeIndex;
				for (uint32 SerialToHarvest = OldestSerial; SerialToHarvest <= HarvestMax; ++SerialToHarvest)
				{
					const auto Entry = History.Positions.GetEntryUnlocked(ForwardIndex);
					// Read without the slot's lock, so the writer can overwrite it underneath us.
					// The serial comes back with the item: a mismatch means the slot moved on.
					if (Entry.Serial != SerialToHarvest)
					{
						++TornReadCount;
						bHavePrevEndBlock = false;
						bPendingHarvestGap = true;
						History.Positions.IncrementIndex(ForwardIndex);
						continue;
					}
					FDebugSampleTime DST;
					DST.SampleCountSeconds = (double)Entry.Item->SampleCount / (double)History.SampleRate;
					DST.SampleCountSecondsPlatformTime = Entry.Item->DebugPlatformTime - GStartTime;
					DST.EntryStampSeconds = Entry.Item->DebugEntryStamp - GStartTime;
					DST.UpToTickSeconds = (MapChain && MapChain->SongMaps)
						? (double)MapChain->SongMaps->TickToMs((float)Entry.Item->UpToTick) / 1000.0
						: 0.0;
					DST.LastInBlock = Entry.Item->bDebugEndBlock;

					// Residue is reconstructed, a pure function of SampleCount and the corrected stamp.
					// Uses DebugEntryStamp to match what the analyzer compared.
					if (Entry.Item->bDiscontinuous)
					{
						AccumulatedResidue = 0.0;
						bHavePrevEndBlock = false;
					}
					if (Entry.Item->bDebugEndBlock)
					{
						if (bHavePrevEndBlock)
						{
							const double DeltaSampleTime = (double)(Entry.Item->SampleCount - PrevEndBlockSampleCount) / (double)History.SampleRate;
							AccumulatedResidue += DeltaSampleTime - (Entry.Item->DebugEntryStamp - PrevEndBlockPlatformTime);
						}
						PrevEndBlockSampleCount = Entry.Item->SampleCount;
						PrevEndBlockPlatformTime = Entry.Item->DebugEntryStamp;
						bHavePrevEndBlock = true;
					}
					DST.Residue = Entry.Item->bDebugEndBlock ? AccumulatedResidue : 0.0;
					DST.Anchor = Entry.Item->IsAnchor();
					DST.AnchorPlatformTime = Entry.Item->IsAnchor() ? Entry.Item->AnchorPlatformTime - GStartTime : 0.0;
					DST.AnchorSeedTime = Entry.Item->IsAnchor() ? Entry.Item->DebugAnchorSeedTime - GStartTime : 0.0;
					DST.Discontinuous = Entry.Item->bDiscontinuous;
					DST.Speed = Entry.Item->CurrentSpeed;
					DST.Tempo = Entry.Item->DebugTempo;
					DST.TransportState = Entry.Item->CurrentTransportState;
					DST.HarvestGap = bPendingHarvestGap;

					// Checked again after the copy, not only before it: the writer can come through while these fields
					// are being read, leaving DST holding a mix of two entries.
					if (History.Positions.GetEntryUnlocked(ForwardIndex).Serial != SerialToHarvest)
					{
						++TornReadCount;
						bHavePrevEndBlock = false;
						bPendingHarvestGap = true;
						History.Positions.IncrementIndex(ForwardIndex);
						continue;
					}
					bPendingHarvestGap = false;
					DebugSampleTimes.Add(DST);

					History.Positions.IncrementIndex(ForwardIndex);
				}
				LastHarvestedSerial = HarvestMax;
				bHasHarvested = true;
			}
		}

		if (DebugTimes.Num() == DebugTimesCount)
		{
			WriteTraces(DisplayName, /*bCompleted*/ true);
		}
	}
}

#endif // WITH_MUSIC_CLOCK_HISTORY_DEBUG
