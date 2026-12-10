// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "HarmonixMidi/SongMaps.h"
#include "HarmonixMidi/SongMapReceiver.h"
#include "HarmonixMidi/MidiFile.h"
#include "HarmonixMidi/MidiReader.h"
#include "HarmonixMidi/MidiConstants.h"
#include "HarmonixMidi/MusicTimeInterval.h"
#include "Algo/BinarySearch.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/FileManagerGeneric.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"
#include "Misc/RuntimeErrors.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SongMaps)

FSongMaps::FSongMaps()
{
}

FSongMaps::FSongMaps(float Bpm, int32 TimeSigNumerator, int32 TimeSigDenominator)
{
	TempoMap.AddTempoInfoPoint(Harmonix::Midi::Constants::BPMToMidiTempo(Bpm), 0);
	BarMap.AddTimeSignatureAtBarIncludingCountIn(0, TimeSigNumerator == 0 ? 4 : TimeSigNumerator, TimeSigDenominator == 0 ? 4 : TimeSigDenominator);
}

FSongMaps::FSongMaps(const ISongMapEvaluator& Other)
{
	TempoMap = Other.GetTempoMap();
	BarMap = Other.GetBarMap();
	BeatMap = Other.GetBeatMap();
	SectionMap = Other.GetSectionMap();
	ChordMap = Other.GetChordMap();
	LengthData = Other.GetSongLengthData();
}

bool FSongMaps::operator==(const FSongMaps& Other) const
{
	if (TrackNames.Num() != Other.TrackNames.Num())
	{
		return false;
	}
	for (int32 TrackIndex = 0; TrackIndex < TrackNames.Num(); ++TrackIndex)
	{
		if (TrackNames[TrackIndex] != Other.TrackNames[TrackIndex])
		{
			return false;
		}
	}
	return	TempoMap == Other.TempoMap &&
		BarMap == Other.BarMap &&
		BeatMap == Other.BeatMap &&
		SectionMap == Other.SectionMap &&
		ChordMap == Other.ChordMap &&
		LengthData == Other.LengthData;
}

void FSongMaps::Init(int32 InTicksPerQuarterNote)
{
	TempoMap.SetTicksPerQuarterNote(InTicksPerQuarterNote);
	TempoMap.Empty();
	BarMap.SetTicksPerQuarterNote(InTicksPerQuarterNote);
	BarMap.Empty();
	BeatMap.SetTicksPerQuarterNote(InTicksPerQuarterNote);
	BeatMap.Empty();
	SectionMap.SetTicksPerQuarterNote(InTicksPerQuarterNote);
	SectionMap.Empty();
	ChordMap.SetTicksPerQuarterNote(InTicksPerQuarterNote);
	ChordMap.Empty();
}

void FSongMaps::Copy(const ISongMapEvaluator& Other, int32 StartTick, int32 EndTick)
{
	EmptyAllMaps();

	TempoMap.Copy(Other.GetTempoMap(), StartTick, EndTick);
	BarMap.Copy(Other.GetBarMap(), StartTick, EndTick);
	BeatMap.Copy(Other.GetBeatMap(), StartTick, EndTick);
	SectionMap.Copy(Other.GetSectionMap(), StartTick, EndTick);
	ChordMap.Copy(Other.GetChordMap(), StartTick, EndTick);

	int32 LastTick = EndTick == -1 ? Other.GetSongLengthData().LastTick : EndTick;
	TempoMap.Finalize(LastTick);
	BarMap.Finalize(LastTick);
	BeatMap.Finalize(LastTick);
	SectionMap.Finalize(LastTick);
	ChordMap.Finalize(LastTick);

	if (EndTick != std::numeric_limits<int32>::max())
	{
		memset(&LengthData, 0, sizeof(LengthData));
		EMidiClockSubdivisionQuantization Division = EMidiClockSubdivisionQuantization::None;
		LengthData.LastTick = QuantizeTickToAnyNearestSubdivision(EndTick, EMidiFileQuantizeDirection::Nearest, Division) - 1;
		LengthData.LengthTicks = LengthData.LastTick + 1;
		LengthData.LengthFractionalBars = BarMap.TickToFractionalBarIncludingCountIn(LengthData.LengthTicks);
	}
	else
	{
		LengthData = Other.GetSongLengthData();
	}
}

bool FSongMaps::LoadFromStdMidiFile(const FString& FilePath)
{
	const FString Filename = FPaths::GetCleanFilename(FilePath);
	IPlatformFile& PlatformFileApi = FPlatformFileManager::Get().GetPlatformFile();
	IFileHandle* FileHandle = PlatformFileApi.OpenRead(*FilePath);
	if (!FileHandle)
	{
		UE_LOGF(LogMIDI, Error, "%ls: Failed to open MIDI file '%ls'", *Filename, *FilePath);
		return false;
	}

	TSharedPtr<FArchiveFileReaderGeneric> Archive = MakeShared<FArchiveFileReaderGeneric>(FileHandle, *Filename, FileHandle->Size());
	return LoadFromStdMidiFile(Archive, Filename);
}

bool FSongMaps::LoadFromStdMidiFile(void* Buffer, int32 BufferSize, const FString& Filename)
{
	FSongMapReceiver MapReceiver(this);
	FStdMidiFileReader Reader(Buffer, BufferSize, Filename, &MapReceiver);
	return ReadWithReader(Reader);
}

bool FSongMaps::LoadFromStdMidiFile(TSharedPtr<FArchive> Archive, const FString& Filename)
{
	FSongMapReceiver MapReceiver(this);
	FStdMidiFileReader Reader(Archive, Filename, &MapReceiver);
	return ReadWithReader(Reader);
}

void FSongMaps::FillInFrameBasedMusicMap(UFrameBasedMusicMap* Map) const
{
	Map->Clear();

	auto TempoMapIterator = TempoMap.GetTempoPoints().begin();
	auto BarMapIterator = BarMap.GetTimeSignaturePoints().begin();

	check(TempoMapIterator != TempoMap.GetTempoPoints().end());
	check(BarMapIterator != BarMap.GetTimeSignaturePoints().end());

	int32 NextTempoPointTick = (*TempoMapIterator).StartTick;
	int32 NextBarPointTick = (*BarMapIterator).StartTick;

	while (NextTempoPointTick != std::numeric_limits<int32>::max() ||
		NextBarPointTick != std::numeric_limits<int32>::max())
	{
		if (NextBarPointTick <= NextTempoPointTick)
		{
			Map->AddTimeSignature(NextBarPointTick, (*BarMapIterator).BarIndex, (*BarMapIterator).TimeSignature.Numerator, (*BarMapIterator).TimeSignature.Denominator);
			++BarMapIterator;
			NextBarPointTick = (BarMapIterator != BarMap.GetTimeSignaturePoints().end()) ? (*BarMapIterator).StartTick : std::numeric_limits<int32>::max();
			continue;
		}
		Map->AddTempo(NextTempoPointTick, TempoMap.TickToMs(NextTempoPointTick),  (*TempoMapIterator).GetBPM());
		++TempoMapIterator;
		NextTempoPointTick = (TempoMapIterator != TempoMap.GetTempoPoints().end()) ? (*TempoMapIterator).StartTick : std::numeric_limits<int32>::max();
	}
}

bool FSongMaps::FinalizeRead(IMidiReader* Reader)
{
	int32 LastTick = Reader->GetLastTick();

	if (Reader->IsFailed())
	{
		EmptyAllMaps();
		return false;
	}

	TempoMap.Finalize(LastTick);
	BarMap.Finalize(LastTick);
	BeatMap.Finalize(LastTick);
	SectionMap.Finalize(LastTick);
	ChordMap.Finalize(LastTick);

	memset(&LengthData, 0, sizeof(LengthData));
	LengthData.LastTick = LastTick;
	LengthData.LengthTicks = LengthData.LastTick + 1;
	LengthData.LengthFractionalBars = BarMap.TickToFractionalBarIncludingCountIn(LengthData.LengthTicks);
	return true;
}

bool FSongMaps::ReadWithReader(FStdMidiFileReader& Reader)
{
	Reader.ReadAllTracks();
	return FinalizeRead(&Reader);
}

void FSongMaps::EmptyAllMaps()
{
	TempoMap.Empty();
	BarMap.Empty();
	BeatMap.Empty();
	SectionMap.Empty();
	ChordMap.Empty();
	TrackNames.Empty();
	LengthData.LastTick = 0;
	LengthData.LengthFractionalBars = 0.0f;
	LengthData.LengthTicks = 0;
}

bool FSongMaps::IsEmpty() const
{
	return 	TempoMap.IsEmpty() &&
			BarMap.IsEmpty() &&
			BeatMap.IsEmpty() &&
			SectionMap.IsEmpty() &&
			ChordMap.IsEmpty() &&
			TrackNames.IsEmpty() &&
			LengthData.LastTick == 0 &&
			LengthData.LengthFractionalBars == 0 &&
			LengthData.LengthTicks == 0;
}

void FSongMaps::SetStartBar(int32 StartBar)
{
	BarMap.SetStartBar(StartBar);
}

void FSongMaps::SetSongLengthTicks(int32 NewLengthTicks)
{
	if (NewLengthTicks < 1)
	{
		UE_LOGF(LogMIDI, Warning, "SetSongLengthTicks: Asked to set length less than 1. That is not possible. Setting to length 1!");
		NewLengthTicks = 1;
	}
	LengthData.LengthTicks = NewLengthTicks;
	LengthData.LastTick = NewLengthTicks - 1;
	LengthData.LengthFractionalBars = BarMap.TickToFractionalBarIncludingCountIn(LengthData.LengthTicks);
}

void FSongMaps::FinalizeBarMap(int32 InLastTick)
{
	BarMap.Finalize(InLastTick);
}

bool FSongMaps::AddTempoInfoPoint(int32 MicrosecondsPerQuarterNote, int32 Tick, bool SortNow)
{
	return TempoMap.AddTempoInfoPoint(MicrosecondsPerQuarterNote, Tick, SortNow);
}

bool FSongMaps::AddTimeSignatureAtBarIncludingCountIn(int32 BarIndex, int32 InNumerator, int32 InDenominator, bool SortNow, bool FailOnError)
{
	return BarMap.AddTimeSignatureAtBarIncludingCountIn(BarIndex, InNumerator, InDenominator, SortNow, FailOnError);
}

FTimeSignaturePoint* FSongMaps::GetMutableTimeSignaturePoint(int32 PointIndex)
{
	if (!BarMap.GetTimeSignaturePoints().IsValidIndex(PointIndex))
	{
		return nullptr;
	}
	return &BarMap.GetTimeSignaturePoint(PointIndex);
}

void FSongMaps::StringLengthToMT(const FString& LengthString, int32& OutBars, int32& OutTicks)
{
	if (BarMap.IsEmpty())
	{
		// GetTimeSignaturePoint below checks that the bar map has points.
		UE_LOGF(LogMIDI, Log, "SongMaps does not contain a Bar Map.");
		return;
	}

	// ASSUMES WE DON'T HAVE A COMPLICATED TIME SIGNATURE.
	// IF WE DID, THEN WE WOULD NEVER GET HERE, AS WE WOULD
	// HAVE DETERMINED THE LENGTH FROM THE MIDI FILE!

	// ALSO: LengthString, being a 'length', is specifying 0 based bars and beats!
	//       And, the return values are lengths, so also 0 based.
	const TCHAR* Walk = *LengthString;
	OutBars = 0;
	int32 Beats = 0;
	OutTicks = 0;

	// get bars...
	int32 Count = 0;
	while (*Walk != ':' && *Walk != 0 && Count < 3)
	{
		OutBars = (OutBars * 10) + ((int32)(*Walk) - (int32)'0');
		Walk++;
		Count++;
	}
	if (*Walk == ':')
	{
		// get beats...
		Count = 0;
		Walk++;
		while (*Walk != ':' && *Walk != 0 && Count < 3)
		{
			Beats = (Beats * 10) + ((int32)(*Walk) - (int32)'0');
			Walk++;
			Count++;
		}
		if (*Walk == ':')
		{
			// get ticks...
			Count = 0;
			Walk++;
			while (*Walk != ':' && *Walk != 0 && Count < 3)
			{
				OutTicks = (OutTicks * 10) + ((int32)(*Walk) - (int32)'0');
				Walk++;
				Count++;
			}
		}
	}
	const FTimeSignaturePoint& TimeSignaturePoint = BarMap.GetTimeSignaturePoint(0);
	OutBars += (Beats == 0 && OutTicks == 0) ? 0 : 1;
	int32 TicksPerBeat = FMath::RoundToInt32(GetTicksPerQuarterNote() * TimeSignaturePoint.TimeSignature.GetQuarterNotesPerBeat());
	int32 TicksPerBar = TicksPerBeat * TimeSignaturePoint.TimeSignature.Numerator;
	OutTicks = (TicksPerBar * OutBars)
		+ (TicksPerBeat * Beats)
		+ OutTicks;
}

FString FSongMaps::GetTrackName(int32 Index) const
{
	if (Index < 0 || Index >= TrackNames.Num())
		return FString();

	return TrackNames[Index];
}

int32 ISongMapEvaluator::GetTicksPerQuarterNote() const
{
	return GetTempoMap().GetTicksPerQuarterNote();
}

float ISongMapEvaluator::TickToMs(float Tick) const
{
	const FTempoMap& TempoMap = GetTempoMap();
	if (TempoMap.IsEmpty())
	{
		UE_LOGF(LogMIDI, Log, "SongMaps does not contain a Tempo Map.");
	}
	return TempoMap.TickToMs(Tick);
}

float ISongMapEvaluator::MsToTick(float Ms) const
{
	const FTempoMap& TempoMap = GetTempoMap();
	if (TempoMap.IsEmpty())
	{
		UE_LOGF(LogMIDI, Log, "SongMaps does not contain a Tempo Map.");
	}
	return TempoMap.MsToTick(Ms);
}

float ISongMapEvaluator::GetCountInSeconds() const
{
	const FBarMap& BarMap = GetBarMap();
	const FTempoMap& TempoMap = GetTempoMap();
	float BarOneBeatOneTick = BarMap.MusicTimestampToTick({ 1, 1.0f });
	return TempoMap.TickToMs(BarOneBeatOneTick) / 1000.f;
}

float ISongMapEvaluator::GetSongLengthMs() const
{
	return TickToMs(GetSongLengthData().LengthTicks);
}

int32 ISongMapEvaluator::GetSongLengthBeats() const
{
	const FBeatMap& BeatMap = GetBeatMap();
	if (!BeatMap.IsEmpty())
	{
		return BeatMap.GetNumMapPoints();
	}

	return FMath::Floor(TickToBeat(GetSongLengthData().LastTick) - TickToBeat(0));
}

float ISongMapEvaluator::GetSongLengthBars() const
{
	const FSongLengthData& LengthData = GetSongLengthData();
	return LengthData.LengthFractionalBars;
}

bool ISongMapEvaluator::LengthIsAPerfectSubdivision() const
{
	const FBarMap& BarMap = GetBarMap();
	const FSongLengthData& LengthData = GetSongLengthData();
	const int32 TicksPerQuarterNote = BarMap.GetTicksPerQuarterNote();
	int32 BarIndex = 0;
	int32 BeatInBar = 0;
	int32 TickIndexInBeat = 0;
	BarMap.TickToBarBeatTickIncludingCountIn(LengthData.LengthTicks, BarIndex, BeatInBar, TickIndexInBeat);
	// The smallest subdivision we will consider is a 64th note triplet. 
	// A sixty fourth note triplet divides a quarter note into 24 parts. 
	int32 TicksPer64thTriplet = TicksPerQuarterNote / 24;
	int32 TicksPer64th = TicksPerQuarterNote / 16;
	return (TickIndexInBeat % TicksPer64thTriplet) == 0 || (TickIndexInBeat % TicksPer64th) == 0;
}

int32 ISongMapEvaluator::QuantizeTickToAnyNearestSubdivision(int32 InTick, EMidiFileQuantizeDirection Direction, EMidiClockSubdivisionQuantization& Division) const
{
	const FBarMap& BarMap = GetBarMap();
	const int32 TicksPerQuarterNote = BarMap.GetTicksPerQuarterNote();
	int32 BarIndex = 0;
	int32 BeatInBar = 0;
	int32 TickIndexInBeat = 0;
	int32 TicksPerBar = 0;
	int32 TicksPerBeat = 0;
	BarMap.TickToBarBeatTickIncludingCountIn(InTick, BarIndex, BeatInBar, TickIndexInBeat, &TicksPerBar, &TicksPerBeat);
	int32 BeatIndex = BeatInBar - 1; // BeatInBar is 1 bases!

	if (BeatIndex == 0 && TickIndexInBeat == 0)
	{
		Division = EMidiClockSubdivisionQuantization::Bar;
		return InTick;
	}
	if (TickIndexInBeat == 0)
	{
		Division = EMidiClockSubdivisionQuantization::Beat;
		return InTick;
	}

	// Not so simple. Now we need to know the time signature...
	int32 ZeroPoint = 0;
	FTimeSignature TimeSignature(4, 4);
	int32 BarMapPointIndex = BarMap.GetPointIndexForTick(InTick);
	if (BarMapPointIndex >= 0)
	{
		const FTimeSignaturePoint& TimeSignaturePoint = BarMap.GetTimeSignaturePoint(BarMapPointIndex);
		TimeSignature = TimeSignaturePoint.TimeSignature;
		ZeroPoint = TimeSignaturePoint.StartTick;
	}

	// We "start" the quantization grid at the nearest proceeding time signature change...
	int32 TickAtTimeSignature = InTick - ZeroPoint;
	EMidiClockSubdivisionQuantization BestDivision = EMidiClockSubdivisionQuantization::None;
	int32 BestDistanceFromDivision = std::numeric_limits<int32>::max();
	
	auto TryDivision = [this, &TickAtTimeSignature, &BestDivision, &BestDistanceFromDivision, &TimeSignature, &Division, &Direction, &TicksPerQuarterNote](EMidiClockSubdivisionQuantization TryDivision)
		{
			int32 TicksPerDivision = Harmonix::Midi::Constants::SubdivisionToMidiTicks(TryDivision, TimeSignature, TicksPerQuarterNote);
			int32 DistanceFromDivision = TickAtTimeSignature % TicksPerDivision;
			switch (Direction)
			{
			case EMidiFileQuantizeDirection::Up:
				DistanceFromDivision -= TicksPerDivision;
				break;
			case EMidiFileQuantizeDirection::Down:
				// nothing to do here
				break;
			default:
			case EMidiFileQuantizeDirection::Nearest:
				if (DistanceFromDivision > (TicksPerDivision / 2))
					DistanceFromDivision -= TicksPerDivision;
				break;
			}
			if (DistanceFromDivision == 0)
			{
				Division = TryDivision;
				return true;
			}
			else if (FMath::Abs(BestDistanceFromDivision) > FMath::Abs(DistanceFromDivision))
			{
				BestDivision = TryDivision;
				BestDistanceFromDivision = DistanceFromDivision;
			}
			return false;
		};

	if (TryDivision(EMidiClockSubdivisionQuantization::Bar))
		return InTick;
	if (TryDivision(EMidiClockSubdivisionQuantization::Beat))
		return InTick;
	if (TryDivision(EMidiClockSubdivisionQuantization::QuarterNote))
		return InTick;
	if (TryDivision(EMidiClockSubdivisionQuantization::QuarterNoteTriplet))
		return InTick;
	if (TryDivision(EMidiClockSubdivisionQuantization::EighthNote))
		return InTick;
	if (TryDivision(EMidiClockSubdivisionQuantization::EighthNoteTriplet))
		return InTick;
	if (TryDivision(EMidiClockSubdivisionQuantization::SixteenthNote))
		return InTick;
	if (TryDivision(EMidiClockSubdivisionQuantization::SixteenthNoteTriplet))
		return InTick;
	if (TryDivision(EMidiClockSubdivisionQuantization::ThirtySecondNote))
		return InTick;

	Division = BestDivision;
	return ZeroPoint + (TickAtTimeSignature - BestDistanceFromDivision);
}

int32 ISongMapEvaluator::QuantizeTickToNearestSubdivision(int32 InTick, EMidiFileQuantizeDirection Direction, EMidiClockSubdivisionQuantization Division) const
{
	int32 LowerTick = 0;
	int32 UpperTick = 0;
	GetTicksForNearestSubdivision(InTick, Division, LowerTick, UpperTick);
	if (Direction == EMidiFileQuantizeDirection::Down)
		return LowerTick;
	if (Direction == EMidiFileQuantizeDirection::Up)
		return UpperTick;
	if ((InTick - LowerTick) < (UpperTick - InTick))
		return LowerTick;
	return UpperTick;
}

void ISongMapEvaluator::GetTicksForNearestSubdivision(int32 InTick, EMidiClockSubdivisionQuantization Division, int32& LowerTick, int32& UpperTick) const
{
	const FBarMap& BarMap = GetBarMap();
	int32 BarIndex = 0;
	int32 BeatInBar = 0;
	int32 TickIndexInBeat = 0;
	int32 BeatsPerBar = 0;
	int32 TicksPerBeat = 0;
	BarMap.TickToBarBeatTickIncludingCountIn(InTick, BarIndex, BeatInBar, TickIndexInBeat, &BeatsPerBar, &TicksPerBeat);
	int32 TicksInBar = BeatsPerBar * TicksPerBeat;

	if (Division == EMidiClockSubdivisionQuantization::Bar)
	{
		LowerTick = BarMap.BarBeatTickIncludingCountInToTick(BarIndex, 1, 0);
		UpperTick = LowerTick + TicksInBar;
		return;
	}

	if (Division == EMidiClockSubdivisionQuantization::Beat)
	{
		LowerTick = BarMap.BarBeatTickIncludingCountInToTick(BarIndex, BeatInBar, 0);
		UpperTick = LowerTick + TicksPerBeat;
		return;
	}

	// Not so simple. Now we need to know the time signature...
	int32 ZeroPoint = 0;
	FTimeSignature TimeSignature(4, 4);
	int32 BarMapPointIndex = BarMap.GetPointIndexForTick(InTick);
	if (BarMapPointIndex >= 0)
	{
		const FTimeSignaturePoint& TimeSignaturePoint = BarMap.GetTimeSignaturePoint(BarMapPointIndex);
		TimeSignature = TimeSignaturePoint.TimeSignature;
		ZeroPoint = TimeSignaturePoint.StartTick;
	}

	// We "start" the quantization grid at the nearest proceeding time signature change...
	int32 TickAtTimeSignature = InTick - ZeroPoint;
	const int32 TicksInSubdivision = SubdivisionToMidiTicks(Division, InTick);
	const int32 TickError = FMath::WrapExclusive(TickAtTimeSignature, 0, TicksInSubdivision);
	// Now that we know the tick error we can apply it to our original input tick...
	LowerTick = InTick - TickError;
	UpperTick = LowerTick + TicksInSubdivision;
}

FMusicalTime ISongMapEvaluator::SecondsToMusicalTime(double Seconds) const
{
	float InMs = static_cast<float>(Seconds * 1000.0);
	return TickToMusicalTime(MsToTick(InMs));
}

FMusicalTime ISongMapEvaluator::BarToMusicalTime(float Bar) const
{
	return TickToMusicalTime(BarToTick(Bar));
}

FMusicalTime ISongMapEvaluator::TickToMusicalTime(float Tick) const
{
	const int32 WholeTick = FMath::FloorToInt32(Tick);
	int32 OutBarIndex;  // 0 based
	int32 OutBeatInBar; // 1 based
	int32 OutTickIndex; // 0 based
	int32 OutBeatsPerBar;
	int32 OutTicksPerBeat;
	TickToBarBeatTick(WholeTick, OutBarIndex, OutBeatInBar, OutTickIndex, &OutBeatsPerBar, &OutTicksPerBeat);
	OutBeatInBar--; // NOW 0 based

	const double TicksIntoBar = (OutBeatInBar * OutTicksPerBeat + OutTickIndex) + (double(Tick) - WholeTick);

	FMusicalTime Result;
	Result.Bar = OutBarIndex;
	Result.TicksPerBeat = OutTicksPerBeat * MusicalTime::TicksPerQuarterNote / GetTicksPerQuarterNote();
	Result.TicksPerBar = Result.TicksPerBeat * OutBeatsPerBar;
	Result.TickInBar = FMath::FloorToInt32(TicksIntoBar * MusicalTime::TicksPerQuarterNote / GetTicksPerQuarterNote());
	return Result;
}

int32 ISongMapEvaluator::MusicalTimeToTick(const FMusicalTime& MusicalTime, EMidiFileQuantizeDirection Rounding) const
{
	if (!MusicalTime.IsValid())
	{
		return BarIndexToTick(0);
	}

	int32 BeatsPerBar = 0;
	int32 TicksPerBeat = 0;
	const int32 BarStartTick = BarIndexToTick(MusicalTime.Bar, &BeatsPerBar, &TicksPerBeat);
	const double TicksIntoBar = double(MusicalTime.TickInBar) * BeatsPerBar * TicksPerBeat / MusicalTime.TicksPerBar;

	switch (Rounding)
	{
	case EMidiFileQuantizeDirection::Up:
		return BarStartTick + FMath::CeilToInt32(TicksIntoBar);
	case EMidiFileQuantizeDirection::Down:
		return BarStartTick + FMath::FloorToInt32(TicksIntoBar);
	default:
		return BarStartTick + FMath::RoundToInt32(TicksIntoBar);
	}
}

FString ISongMapEvaluator::GetSongLengthString() const
{
	const FBarMap& BarMap = GetBarMap();
	const FSongLengthData& LengthData = GetSongLengthData();
	int32 BarIndex;
	int32 BeatInBar;
	int32 TickIndexInBeat;
	int32 BeatsPerBar;
	int32 TicksPerBeat;
	BarMap.TickToBarBeatTickIncludingCountIn(LengthData.LengthTicks, BarIndex, BeatInBar, TickIndexInBeat, &BeatsPerBar, &TicksPerBeat);
	int32 BeatIndex = BeatInBar - 1; // BeatInBar is 1 based
	return FString::Printf(TEXT("%d | %.3f"), BarIndex, (float)BeatIndex + (float)TickIndexInBeat / (float)TicksPerBeat );
}

///////////////////////////////////////////////////////////////////////////////////
// TEMPO
const FTempoInfoPoint* ISongMapEvaluator::GetTempoInfoAtMs(float Ms) const
{
	int32 Tick = int32(MsToTick(Ms));
	return GetTempoMap().GetTempoPointAtTick(Tick);
}

const FTempoInfoPoint* ISongMapEvaluator::GetTempoInfoAtTick(int32 Tick) const
{
	const FTempoMap& TempoMap = GetTempoMap();
	if (TempoMap.IsEmpty())
	{
		UE_LOGF(LogMIDI, Log, "SongMaps does not contain a Tempo Map.");
	}
	return TempoMap.GetTempoPointAtTick(Tick);
}

int32 ISongMapEvaluator::GetTempoPointIndexAtTick(int32 Tick) const
{
	const FTempoMap& TempoMap = GetTempoMap();
	if (TempoMap.IsEmpty())
	{
		UE_LOGF(LogMIDI, Log, "SongMaps does not contain a Tempo Map.");
	}
	return TempoMap.GetTempoPointIndexAtTick(Tick);
}

const FTempoInfoPoint* ISongMapEvaluator::GetTempoInfoPoint(int32 PointIndex) const
{
	const FTempoMap& TempoMap = GetTempoMap();
	if (!TempoMap.GetTempoPoints().IsValidIndex(PointIndex))
	{
		return nullptr;
	}
	return &TempoMap.GetTempoPoints()[PointIndex];
}

int32 ISongMapEvaluator::GetNumTempoChanges() const
{
	return GetTempoMap().GetNumTempoChangePoints();
}

int32 ISongMapEvaluator::GetTempoChangePointTick(int32 PointIndex) const
{
	const FTempoMap& TempoMap = GetTempoMap();
	if (!TempoMap.GetTempoPoints().IsValidIndex(PointIndex))
	{
		return 0;
	}
	return TempoMap.GetTempoChangePointTick(PointIndex);
}

float ISongMapEvaluator::GetTempoAtMs(float Ms) const
{
	const FTempoMap& TempoMap = GetTempoMap();
	if (TempoMap.IsEmpty())
	{
		UE_LOGF(LogMIDI, Log, "SongMaps does not contain a Tempo Map.");
		// Not the empty tempo map's 75 BPM default.
		return 0.0f;
	}
	int32 Tick = int32(MsToTick(Ms));
	return TempoMap.GetTempoAtTick(Tick);
}

float ISongMapEvaluator::GetTempoAtTick(int32 Tick) const
{
	const FTempoMap& TempoMap = GetTempoMap();
	if (TempoMap.IsEmpty())
	{
		UE_LOGF(LogMIDI, Log, "SongMaps does not contain a Tempo Map.");
		// Not the empty tempo map's 75 BPM default.
		return 0.0f;
	}
	return TempoMap.GetTempoAtTick(Tick);
}

bool ISongMapEvaluator::TempoMapIsEmpty() const
{
	return GetTempoMap().GetNumTempoChangePoints() == 0; 
}

///////////////////////////////////////////////////////////////////////////////////
// BEAT
float ISongMapEvaluator::BeatToMs(float Beat) const
{
	return TickToMs(BeatToTick(Beat));
}

float ISongMapEvaluator::BeatToTick(float Beat) const
{
	if (const FBeatMap& BeatMap = GetBeatMap(); !BeatMap.IsEmpty())
	{
		// Past either end of the beat map, the nearest beat's length carries on.
		const int32 BeatIndex = FMath::Clamp(FMath::FloorToInt32(Beat), 0, BeatMap.GetNumMapPoints() - 1);
		const FBeatMapPoint& BeatInfo = BeatMap.GetBeatPointInfo(BeatIndex);
		return BeatInfo.StartTick + (Beat - BeatIndex) * BeatInfo.LengthTicks;
	}
	if (const FBarMap& BarMap = GetBarMap(); !BarMap.IsEmpty())
	{
		return BarMap.FractionalBeatIncludingCountInToTick(Beat);
	}
	// Not a tick from the empty bar map's 4/4 default.
	return 0.0f;
}

float ISongMapEvaluator::GetMsPerBeatAtMs(float Ms) const
{
	int32 Tick = int32(MsToTick(Ms));
	return GetMsPerBeatAtTick(Tick);
}

float ISongMapEvaluator::GetMsPerBeatAtTick(int32 Tick) const
{
	const FBeatMapPoint* BeatInfo = GetBeatPointInfoAtTick(Tick);
	if (!BeatInfo)
	{
		// In midi, tempo is always quarter notes per minute. Without a beat map,
		// a beat is the divisor in the time signature, which might not be a 
		// quarter note. So we will convert here...
		float QuarterNotesPerMinute = GetTempoAtTick(Tick);
		const FTimeSignature* TimeSignature = GetTimeSignatureAtTick(Tick);
		float BeatsPerMinute = TimeSignature ? QuarterNotesPerMinute * TimeSignature->GetBeatsPerQuarterNote() : 0.0f;
		return BeatsPerMinute > 0.0f ? 60000.0f / BeatsPerMinute : 0.0f;
	}
	return TickToMs(float(BeatInfo->StartTick + BeatInfo->LengthTicks)) - TickToMs(float(BeatInfo->StartTick));
}

float ISongMapEvaluator::MsToBeat(float Ms) const
{
	float Tick = MsToTick(Ms);
	return TickToBeat(Tick);
}

float ISongMapEvaluator::TickToBeat(float Tick) const
{
	if (const FBeatMap& BeatMap = GetBeatMap(); !BeatMap.IsEmpty())
	{
		// Past either end of the beat map, the nearest beat's length carries on.
		int32 BeatIndex = BeatMap.GetPointIndexForTick(FMath::FloorToInt32(Tick));
		if (BeatIndex == INDEX_NONE)
		{
			BeatIndex = Tick < BeatMap.GetBeatPointInfo(0).StartTick ? 0 : BeatMap.GetNumMapPoints() - 1;
		}
		const FBeatMapPoint& BeatInfo = BeatMap.GetBeatPointInfo(BeatIndex);
		return BeatInfo.LengthTicks > 0 ? BeatIndex + (Tick - BeatInfo.StartTick) / BeatInfo.LengthTicks : float(BeatIndex);
	}
	if (const FBarMap& BarMap = GetBarMap(); !BarMap.IsEmpty())
	{
		const FTimeSignaturePoint& FirstPoint = BarMap.GetTimeSignaturePoint(0);
		if (Tick < FirstPoint.StartTick)
		{
			// Before the first time signature, its beat length carries on.
			return FirstPoint.BeatIndex + (Tick - FirstPoint.StartTick) / BarMap.GetTicksInBeatAfterPoint(0);
		}
		return BarMap.TickToFractionalBeatIncludingCountIn(Tick);
	}
	// Not a beat from the empty bar map's 4/4 default.
	return 0.0f;
}

int32 ISongMapEvaluator::GetBeatIndexAtMs(float Ms) const
{
	int32 Tick = int32(MsToTick(Ms));
	return GetBeatIndexAtTick(Tick);
}

int32 ISongMapEvaluator::GetBeatIndexAtTick(int32 Tick) const
{
	const FBeatMap& BeatMap = GetBeatMap();
	if (!BeatMap.IsEmpty())
	{
		return BeatMap.GetPointIndexForTick(Tick);

	}
	const FBarMap& BarMap = GetBarMap();
	if (!BarMap.IsEmpty())
	{
		return FMath::Floor(BarMap.TickToFractionalBeatIncludingCountIn(Tick));
	}
	// Not a beat from the empty bar map's 4/4 default.
	return INDEX_NONE;
}

EMusicalBeatType ISongMapEvaluator::GetBeatTypeAtMs(float Ms) const
{
	int32 Tick = int32(MsToTick(Ms));
	return GetBeatTypeAtTick(Tick);
}

EMusicalBeatType ISongMapEvaluator::GetBeatTypeAtTick(int32 Tick) const
{
	const FBeatMap& BeatMap = GetBeatMap();
	if (BeatMap.IsEmpty())
	{
		UE_LOGF(LogMIDI, Log, "SongMaps does not contain a Beat Map.");
		// Not the empty beat map's 4/4 downbeats.
		return EMusicalBeatType::Normal;
	}
	return BeatMap.GetBeatTypeAtTick(Tick);
}

const FBeatMapPoint* ISongMapEvaluator::GetBeatPointInfoAtMs(float Ms, int32* PointIndex) const
{
	return GetBeatPointInfoAtTick(int32(MsToTick(Ms)), PointIndex);
}

const FBeatMapPoint* ISongMapEvaluator::GetBeatPointInfoAtTick(int32 Tick, int32* PointIndex) const
{
	const FBeatMap& BeatMap = GetBeatMap();
	if (PointIndex)
	{
		*PointIndex = BeatMap.GetPointIndexForTick(Tick);
		return *PointIndex >= 0 ? &BeatMap.GetBeatPointInfo(*PointIndex) : nullptr;		
	}
	return BeatMap.GetPointInfoForTick(Tick);
}

float ISongMapEvaluator::GetBeatInBarAtMs(float Ms) const
{
	float Tick = MsToTick(Ms);
	return GetBeatInBarAtTick(Tick);
}

float ISongMapEvaluator::GetBeatInBarAtTick(float Tick) const
{
	if (const FBeatMap& BeatMap = GetBeatMap(); !BeatMap.IsEmpty())
	{
		return BeatMap.GetBeatInBarAtTick(Tick);
	}
	if (const FBarMap& BarMap = GetBarMap(); !BarMap.IsEmpty())
	{
		return BarMap.TickToMusicTimestamp(Tick).Beat;
	}
	// Not a beat from the empty bar map's 4/4 default.
	return 0.0f;
}

int32 ISongMapEvaluator::GetNumBeatsInBarAtMs(float Ms) const
{
	int32 Tick = int32(MsToTick(Ms));
	return GetNumBeatsInBarAtTick(Tick);
}

int32 ISongMapEvaluator::GetNumBeatsInBarAtTick(int32 Tick) const
{
	if (const FBeatMap& BeatMap = GetBeatMap(); !BeatMap.IsEmpty())
	{
		return BeatMap.GetNumBeatsInBarAtTick(Tick);
	}
	if (const FBarMap& BarMap = GetBarMap(); !BarMap.IsEmpty())
	{
		int32 BeatsPerBar = 0;
		BarMap.TickToMusicTimestamp(float(Tick), &BeatsPerBar);
		return BeatsPerBar;
	}
	// Not the empty bar map's 4/4 default.
	return 0;
}

bool ISongMapEvaluator::BeatMapIsEmpty() const
{
	return GetBeatMap().GetNumMapPoints() == 0; 
}

///////////////////////////////////////////////////////////////////////////////////
// Time Signature

int32 ISongMapEvaluator::GetStartBar() const
{
	const FBarMap& BarMap = GetBarMap();
	return BarMap.GetStartBar();
}

int32 ISongMapEvaluator::GetNumTimeSignatureChanges() const
{
	return GetBarMap().GetNumTimeSignaturePoints();
}

const FTimeSignature* ISongMapEvaluator::GetTimeSignatureAtMs(float Ms) const
{
	int32 Tick = int32(MsToTick(Ms));
	return GetTimeSignatureAtTick(Tick);
}

const FTimeSignature* ISongMapEvaluator::GetTimeSignatureAtTick(int32 Tick) const
{
	const FBarMap& BarMap = GetBarMap();
	if (BarMap.IsEmpty())
	{
		UE_LOGF(LogMIDI, Log, "SongMaps does not contain a Bar Map.");
		// Not the empty bar map's 4/4 default.
		return nullptr;
	}
	return &BarMap.GetTimeSignatureAtTick(Tick);
}

int32 ISongMapEvaluator::GetTimeSignaturePointIndexAtTick(int32 Tick) const
{
	const FBarMap& BarMap = GetBarMap();
	if (BarMap.IsEmpty())
	{
		UE_LOGF(LogMIDI, Log, "SongMaps does not contain a Bar Map.");
	}
	return BarMap.GetPointIndexForTick(Tick);
}

const FTimeSignature* ISongMapEvaluator::GetTimeSignatureAtMusicTimestampBar(int32 BarNumber) const
{
	const FBarMap& BarMap = GetBarMap();
	if (BarMap.IsEmpty())
	{
		UE_LOGF(LogMIDI, Log, "SongMaps does not contain a Bar Map.");
		// Not the empty bar map's 4/4 default.
		return nullptr;
	}
	return &BarMap.GetTimeSignatureAtBar(BarNumber);
}

const FTimeSignaturePoint* ISongMapEvaluator::GetTimeSignaturePointAtTick(int32 Tick) const
{
	return GetBarMap().GetTimeSignaturePointForTick(Tick);
}

const FTimeSignaturePoint* ISongMapEvaluator::GetTimeSignaturePoint(int32 PointIndex) const
{
	return &GetBarMap().GetTimeSignaturePoint(PointIndex);
}

int32 ISongMapEvaluator::GetTimeSignatureChangePointTick(int32 PointIndex)
{
	const FBarMap& BarMap = GetBarMap();
	if (!BarMap.GetTimeSignaturePoints().IsValidIndex(PointIndex))
	{
		return 0;
	}
	return BarMap.GetTimeSignatureChangePointTick(PointIndex);
}

float ISongMapEvaluator::MsToBar(float Ms) const
{
	float Tick = MsToTick(Ms);
	return TickToBar(Tick);
}

float ISongMapEvaluator::BarToMs(float Bar) const
{
	const float Tick = GetBarMap().FractionalBarIncludingCountInToTick(Bar);
	return TickToMs(Tick);
}

float ISongMapEvaluator::GetMsPerBarAtMs(float Ms) const
{
	float Tick = MsToTick(Ms);
	return GetMsPerBarAtTick(Tick);
}

float ISongMapEvaluator::GetMsPerBarAtTick(float Tick) const
{
	const float Bpm = GetTempoMap().GetTempoAtTick(int32(Tick)); // quarter notes per minute
	if (Bpm > 0.0f)
	{
		if (const FTimeSignature* TimeSignature = GetTimeSignatureAtTick(int32(Tick)))
		{
			return TimeSignature->GetQuarterNotesPerBar() * 60000.0f / Bpm;
		}
	}
	return 0.0f;
}

bool ISongMapEvaluator::BarMapIsEmpty() const
{
	return GetBarMap().GetNumTimeSignaturePoints() == 0; 
}

FMusicTimestamp ISongMapEvaluator::TickToMusicTimestamp(float Tick, int32* OutBeatsPerBar) const
{
	return GetBarMap().TickToMusicTimestamp(Tick, OutBeatsPerBar);
}

int32 ISongMapEvaluator::BarIndexToTick(int32 BarIndex, int32* OutBeatsPerBar, int32* OutTicksPerBeat) const
{
	return GetBarMap().BarIncludingCountInToTick(BarIndex, OutBeatsPerBar, OutTicksPerBeat);
}

int32 ISongMapEvaluator::BarBeatTickToTick(int32 BarIndex, int32 BeatInBar, int32 TickInBeat) const
{
	return GetBarMap().BarBeatTickIncludingCountInToTick(BarIndex, BeatInBar, TickInBeat);
}

float ISongMapEvaluator::BarToTick(float Bar) const
{
	return GetBarMap().FractionalBarIncludingCountInToTick(Bar);
}

int32 ISongMapEvaluator::GetBarIndexAtTick(int32 Tick) const
{
	return GetBarMap().TickToBarIncludingCountIn(Tick);
}

float ISongMapEvaluator::TickToBar(float Tick) const
{
	return GetBarMap().TickToFractionalBarIncludingCountIn(Tick);
}

void ISongMapEvaluator::TickToBarBeatTick(int32 RawTick, int32& OutBarIndex, int32& OutBeatInBar, int32& OutTickIndexInBeat, int32* OutBeatsPerBar, int32* OutTicksPerBeat) const
{
	GetBarMap().TickToBarBeatTickIncludingCountIn(RawTick, OutBarIndex, OutBeatInBar, OutTickIndexInBeat, OutBeatsPerBar, OutTicksPerBeat);
}

void FSongMaps::SetLengthTotalBars(int32 Bars)
{
	check(Bars >= 0);
	memset(&LengthData, 0, sizeof(LengthData));
	LengthData.LengthTicks = BarMap.BarIncludingCountInToTick(Bars);
	LengthData.LastTick = LengthData.LengthTicks - 1;
	LengthData.LengthFractionalBars = Bars;
}

void FSongMaps::AddTempoChange(int32 Tick, float QuarterNotesPerMinute)
{
	int32 MidiTempo = Harmonix::Midi::Constants::BPMToMidiTempo(QuarterNotesPerMinute);
	AddTempoInfoPoint(MidiTempo, Tick);
}

void FSongMaps::AddTimeSigChange(int32 Tick, int32 InTimeSigNum, int32 InTimeSigDenom)
{
	// Time signature changes can only happen at the beginning of a bar,
	// so round up to the next bar boundary...
	int32 AbsoluteBar = FMath::CeilToInt32(TickToBar(Tick));
	Tick = BarBeatTickToTick(AbsoluteBar, 1, 0);
	int32 TimeSigNum = FMath::Clamp(InTimeSigNum, 1, 64);
	int32 TimeSigDenom = FMath::Clamp(InTimeSigDenom, 1, 64);
	AddTimeSignatureAtBarIncludingCountIn(AbsoluteBar, TimeSigNum, TimeSigDenom);
}

int32 ISongMapEvaluator::MusicTimestampToQuantizedTick(const FMusicTimestamp& Timestamp, const EMidiClockSubdivisionQuantization Quantize) const
{
	const FBarMap& BarMap = GetBarMap();
	return BarMap.CalculateMidiTick(Timestamp, Quantize);
}

int32 ISongMapEvaluator::SubdivisionToMidiTicks(const EMidiClockSubdivisionQuantization Division, const int32 AtTick) const
{
	const FBarMap& BarMap = GetBarMap();
	return BarMap.SubdivisionToMidiTicks(Division, AtTick);
}

float ISongMapEvaluator::StepSubdivisions(float Tick, EMidiClockSubdivisionQuantization Subdivision, int32 Count) const
{
	if (Subdivision == EMidiClockSubdivisionQuantization::None)
	{
		return Tick;
	}
	// Steps between two time signature changes share a length, so each run of them is one jump.
	const TArray<FTimeSignaturePoint>& Points = GetBarMap().GetTimeSignaturePoints();
	while (Count > 0)
	{
		const int32 AtTick = FMath::Max(FMath::FloorToInt32(Tick), 0);
		const int32 Length = SubdivisionToMidiTicks(Subdivision, AtTick);
		if (Length <= 0)
		{
			break;
		}
		const int32 NextChange = Algo::UpperBoundBy(Points, AtTick, &FTimeSignaturePoint::StartTick);
		const int32 Steps = Points.IsValidIndex(NextChange)
			? FMath::Clamp(FMath::CeilToInt32((Points[NextChange].StartTick - Tick) / Length), 1, Count)
			: Count;
		Tick += static_cast<float>(Steps) * Length;
		Count -= Steps;
	}
	while (Count < 0)
	{
		const int32 AtTick = FMath::Max(FMath::CeilToInt32(Tick) - 1, 0);
		const int32 Length = SubdivisionToMidiTicks(Subdivision, AtTick);
		if (Length <= 0)
		{
			break;
		}
		// Ticks before the song share the first time signature's length.
		const int32 Change = Algo::UpperBoundBy(Points, AtTick, &FTimeSignaturePoint::StartTick) - 1;
		const int32 Steps = Points.IsValidIndex(Change) && Points[Change].StartTick > 0
			? FMath::Clamp(FMath::CeilToInt32((Tick - Points[Change].StartTick) / Length), 1, -Count)
			: -Count;
		Tick -= static_cast<float>(Steps) * Length;
		Count += Steps;
	}
	return Tick;
}

FMusicTimestamp ISongMapEvaluator::IncrementTimestampByInterval(const FMusicTimestamp& Timestamp, const FMusicTimeInterval& Interval) const
{
	return TickToMusicTimestamp(StepSubdivisions(MusicTimestampToTick(Timestamp), Interval.Interval, Interval.IntervalMultiplier));
}

FMusicTimestamp ISongMapEvaluator::IncrementTimestampByOffset(const FMusicTimestamp& Timestamp, const FMusicTimeInterval& Interval) const
{
	const float Tick = MusicTimestampToTick(Timestamp);
	const float OffsetTick = StepSubdivisions(Tick, Interval.Offset, Interval.OffsetMultiplier);
	if (FMath::IsNearlyEqual(OffsetTick, Tick))
	{
		return Timestamp;
	}
	const int32 IntervalCount = OffsetTick < Tick ? -FMath::Abs(Interval.IntervalMultiplier) : FMath::Abs(Interval.IntervalMultiplier);
	float IntervalStart = Tick;
	float IntervalEnd = StepSubdivisions(IntervalStart, Interval.Interval, IntervalCount);
	if (FMath::IsNearlyEqual(IntervalEnd, IntervalStart))
	{
		return Timestamp;
	}
	// Drops whole intervals from the offset.
	while (IntervalEnd != IntervalStart && (IntervalCount > 0 ? IntervalEnd <= OffsetTick : IntervalEnd >= OffsetTick))
	{
		IntervalStart = IntervalEnd;
		IntervalEnd = StepSubdivisions(IntervalStart, Interval.Interval, IntervalCount);
	}
	return TickToMusicTimestamp(Tick + OffsetTick - IntervalStart);
}

float ISongMapEvaluator::MusicTimestampToTick(const FMusicTimestamp& Timestamp) const
{
	const FBarMap& BarMap = GetBarMap();
	return BarMap.MusicTimestampToTick(Timestamp);
}

int32 ISongMapEvaluator::MusicTimestampBarToTick(int32 BarNumber, int32* OutBeatsPerBar, int32* OutTicksPerBeat) const
{
	const FBarMap& BarMap = GetBarMap();
	return BarMap.MusicTimestampBarToTick(BarNumber, OutBeatsPerBar, OutTicksPerBeat);
}

///////////////////////////////////////////////////////////////////////////////////
// Sections

const TArray<FSongSection>& ISongMapEvaluator::GetSections() const
{
	const FSectionMap& SectionMap = GetSectionMap();
	return SectionMap.GetSections();
}

int32 ISongMapEvaluator::GetNumSections() const
{
	const FSectionMap& SectionMap = GetSectionMap();
	return SectionMap.GetNumSections();
}

const FSongSection* ISongMapEvaluator::GetSectionAtMs(float Ms) const
{
	int32 Tick = int32(MsToTick(Ms));
	return GetSectionAtTick(Tick);
}

const FSongSection* ISongMapEvaluator::GetSectionAtTick(int32 Tick) const
{
	return GetSectionMap().TickToSection(Tick);
}

int32 ISongMapEvaluator::GetSectionIndexAtTick(int32 Tick) const
{
	return GetSectionMap().TickToSectionIndex(Tick);
}

int32 ISongMapEvaluator::GetSectionIndex(const FSongSection& Section) const
{
	return GetSectionIndexAtTick(Section.StartTick);
}

const FSongSection* ISongMapEvaluator::GetSectionWithName(const FString& Name) const
{
	const FSectionMap& SectionMap = GetSectionMap();
	if (SectionMap.IsEmpty())
	{
		UE_LOGF(LogMIDI, Log, "SongMaps does not contain a Section Map.");
	}
	return SectionMap.FindSectionInfo(Name);
}

FString ISongMapEvaluator::GetSectionNameAtMs(float Ms) const
{
	int32 Tick = int32(MsToTick(Ms));
	return GetSectionNameAtTick(Tick);
}

FString ISongMapEvaluator::GetSectionNameAtTick(int32 Tick) const
{
	const FSectionMap& SectionMap = GetSectionMap();
	if (SectionMap.IsEmpty())
	{
		UE_LOGF(LogMIDI, Log, "SongMaps does not contain a Section Map.");
	}
	return SectionMap.GetSectionNameAtTick(Tick);
}

float ISongMapEvaluator::GetSectionLengthMsAtMs(float Ms) const
{
	int32 Tick = int32(MsToTick(Ms));
	return GetSectionLengthMsAtTick(Tick);
}

float ISongMapEvaluator::GetSectionStartMsAtMs(float Ms) const
{
	const int32 Tick = int32(MsToTick(Ms));
	const FSongSection* SectionAtTick = GetSectionAtTick(Tick);
	if (!SectionAtTick)
	{
		return 0.0f;
	}

	return TickToMs(float(SectionAtTick->StartTick));
}

float ISongMapEvaluator::GetSectionEndMsAtMs(float Ms) const
{
	const int32 Tick = int32(MsToTick(Ms));
	const FSongSection* SectionAtTick = GetSectionAtTick(Tick);
	if (!SectionAtTick)
	{
		return 0.0f;
	}

	return TickToMs(float(SectionAtTick->EndTick()));
}

float ISongMapEvaluator::GetSectionLengthMsAtTick(int32 Tick) const
{
	const FSongSection* SectionAtTick = GetSectionAtTick(Tick);
	if (!SectionAtTick)
	{
		return 0.0f;
	}

	float StartMs = TickToMs(float(SectionAtTick->StartTick));
	float EndMs = TickToMs(float(SectionAtTick->EndTick()));
	return EndMs - StartMs;
}

bool ISongMapEvaluator::SectionMapIsEmpty() const
{
	return GetSectionMap().GetNumSections() == 0; 
}


///////////////////////////////////////////////////////////////////////////////////
// Chords

const FChordMapPoint* ISongMapEvaluator::GetChordAtMs(float Ms) const
{
	int32 Tick = int32(MsToTick(Ms));
	return GetChordAtTick(Tick);
}

const FChordMapPoint* ISongMapEvaluator::GetChordAtTick(int32 Tick) const
{
	const FChordProgressionMap& ChordMap = GetChordMap();
	if (ChordMap.IsEmpty())
	{
		UE_LOGF(LogMIDI, Log, "SongMaps does not contain a Chord Map.");
	}
	return ChordMap.GetPointInfoForTick(Tick);
}

FName ISongMapEvaluator::GetChordNameAtMs(float Ms) const
{
	int32 Tick = int32(MsToTick(Ms));
	return GetChordNameAtTick(Tick);
}

FName ISongMapEvaluator::GetChordNameAtTick(int32 Tick) const
{
	const FChordProgressionMap& ChordMap = GetChordMap();
	if (ChordMap.IsEmpty())
	{
		UE_LOGF(LogMIDI, Log, "SongMaps does not contain a Chord Map.");
	}
	return ChordMap.GetChordNameAtTick(Tick);
}

float ISongMapEvaluator::GetChordLengthMsAtMs(float Ms) const
{
	int32 Tick = int32(MsToTick(Ms));
	return GetChordLengthMsAtTick(Tick);
}

float ISongMapEvaluator::GetChordLengthMsAtTick(int32 Tick) const
{
	const FChordMapPoint* ChordInfo = GetChordAtTick(Tick);
	if (!ChordInfo)
	{
		return 0.0f;
	}
	float ChordStartMs = TickToMs(float(ChordInfo->StartTick));
	float ChordEndMs = TickToMs(float(ChordInfo->EndTick()));
	return ChordEndMs - ChordStartMs;
}

bool ISongMapEvaluator::ChordMapIsEmpty() const
{
	return GetChordMap().GetNumChords() == 0; 
}

const FTempoMap& FSongMapsWithAlternateTempoSource::GetTempoMap() const
{
	return SongMapsWithTempoMap->GetTempoMap();
}

const FBeatMap& FSongMapsWithAlternateTempoSource::GetBeatMap() const
{
	return SongMapsWithOtherMaps->GetBeatMap();
}

const FBarMap& FSongMapsWithAlternateTempoSource::GetBarMap() const
{
	return SongMapsWithOtherMaps->GetBarMap();
}

const FSectionMap& FSongMapsWithAlternateTempoSource::GetSectionMap() const
{
	return SongMapsWithOtherMaps->GetSectionMap();
}

const FChordProgressionMap& FSongMapsWithAlternateTempoSource::GetChordMap() const
{
	return SongMapsWithOtherMaps->GetChordMap();
}

const FSongLengthData& FSongMapsWithAlternateTempoSource::GetSongLengthData() const
{
	return SongMapsWithOtherMaps->GetSongLengthData();
}
