// Copyright Epic Games, Inc. All Rights Reserved.

#include "FrameBasedMusicMap.h"
#include "Algo/FindLast.h"

DEFINE_LOG_CATEGORY_STATIC(LogMusicMap, Log, All);
#define LOCTEXT_NAMESPACE "FrameBasedMusicMap"

namespace FrameBasedMusicMap
{
	FText GetQuantizationName(int32 Quantization)
	{
		switch (Quantization)
		{
		case ETripletQuantizationTicks::ThirtysecondNoteTriplet:	return LOCTEXT("ThirtySecondNoteTriplet", "1/32 Note Triplet");
		case ETripletQuantizationTicks::SixteenthNoteTriplet:		return LOCTEXT("SixteenthNoteTriplet", "1/16 Note Triplet");
		case ETripletQuantizationTicks::EighthNoteTriplet:			return LOCTEXT("EighthNoteTriplet", "1/8 Note Triplet");
		case ETripletQuantizationTicks::QuarterNoteTriplet:			return LOCTEXT("QuarterNoteTriplet", "1/4 Note Triplet");
		case ETripletQuantizationTicks::HalfNoteTriplet:			return LOCTEXT("HalfNoteTriplet", "1/2 Note Triplet");
		case ETripletQuantizationTicks::WholeNoteTriplet:			return LOCTEXT("WholeNoteTriplet", "Whole Note Triplet");
		
		case EWholeQuantizationTicks::ThirtysecondNote:	return LOCTEXT("ThirtySecondNote", "1/32 Note");
		case EWholeQuantizationTicks::SixteenthNote:	return LOCTEXT("SixteenthNote", "1/16 Note");
		case EWholeQuantizationTicks::EighthNote:		return LOCTEXT("EighthNote", "1/8 Note");
		case EWholeQuantizationTicks::QuarterNote:		return LOCTEXT("QuarterNote", "1/4 Note");
		case EWholeQuantizationTicks::HalfNote:			return LOCTEXT("HalfNote", "1/2 Note");
		case EWholeQuantizationTicks::WholeNote:		return LOCTEXT("WholeNote", "Whole Note");
		case EWholeQuantizationTicks::Bar:				return LOCTEXT("Bar", "Bar");
		case EWholeQuantizationTicks::Beat:				return LOCTEXT("Beat", "Beat");


		case EDottedQuantizationTicks::DottedThirtysecondNote:	return LOCTEXT("DottedThirtySecondNote", "Dotted 1/32 Note");
		case EDottedQuantizationTicks::DottedSixteenthNote:		return LOCTEXT("DottedSixteenthNote", "Dotted 1/16 Note");
		case EDottedQuantizationTicks::DottedEighthNote:		return LOCTEXT("DottedEighthNote", "Dotted 1/8 Note");
		case EDottedQuantizationTicks::DottedQuarterNote:		return LOCTEXT("DottedQuarterNote", "Dotted 1/4 Note");
		case EDottedQuantizationTicks::DottedHalfNote:			return LOCTEXT("DottedHalfNote", "Dotted Half Note");
		case EDottedQuantizationTicks::DottedWholeNote:			return LOCTEXT("DottedWholeNote", "Dotted Whole Note");
		}
		return LOCTEXT("Unknown", "Unrecognized Qunatization Factor");
	}

	TArray<TSharedPtr<int32>> QuantizationOptionsSource = {
		MakeShared<int32>(EWholeQuantizationTicks::Bar),
		MakeShared<int32>(EWholeQuantizationTicks::Beat),
		MakeShared<int32>(EWholeQuantizationTicks::WholeNote),
		MakeShared<int32>(EWholeQuantizationTicks::HalfNote),
		MakeShared<int32>(EWholeQuantizationTicks::QuarterNote),
		MakeShared<int32>(EWholeQuantizationTicks::EighthNote),
		MakeShared<int32>(EWholeQuantizationTicks::SixteenthNote),
		MakeShared<int32>(EWholeQuantizationTicks::ThirtysecondNote),
		MakeShared<int32>(ETripletQuantizationTicks::WholeNoteTriplet),
		MakeShared<int32>(ETripletQuantizationTicks::HalfNoteTriplet),
		MakeShared<int32>(ETripletQuantizationTicks::QuarterNoteTriplet),
		MakeShared<int32>(ETripletQuantizationTicks::EighthNoteTriplet),
		MakeShared<int32>(ETripletQuantizationTicks::SixteenthNoteTriplet),
		MakeShared<int32>(ETripletQuantizationTicks::ThirtysecondNoteTriplet),
		MakeShared<int32>(EDottedQuantizationTicks::DottedWholeNote),
		MakeShared<int32>(EDottedQuantizationTicks::DottedHalfNote),
		MakeShared<int32>(EDottedQuantizationTicks::DottedQuarterNote),
		MakeShared<int32>(EDottedQuantizationTicks::DottedEighthNote),
		MakeShared<int32>(EDottedQuantizationTicks::DottedSixteenthNote),
		MakeShared<int32>(EDottedQuantizationTicks::DottedThirtysecondNote)
	};
}

void UFrameBasedMusicMap::SetFrameResolution(const FFrameRate& NewFrameResolution)
{
	check(NewFrameResolution.IsValid());

	if (NewFrameResolution == FrameResolution)
	{
		return;
	}

	if (FrameResolution.IsValid() && !IsEmpty() && !IsSimple())
	{
		// must be changing sequence's resolution...
		for (FFrameBasedTimeSignaturePoint& Bar : BarMap)
		{
			Bar.OnFrame = FFrameRate::TransformTime(FFrameTime::FromDecimal(Bar.OnFrame), FrameResolution, NewFrameResolution).AsDecimal();
		}
	}

	FrameResolution = NewFrameResolution;
}

void UFrameBasedMusicMap::Init(float InBpm, const FFrameBasedTimeSignature& InTimeSignature)
{
	check(FrameResolution.IsValid());
	Clear();
	TempoMap.Add(FFrameBasedTempoPoint(InBpm, 0, 0.0f));
	BarMap.Add(FFrameBasedTimeSignaturePoint(InTimeSignature, 0, 0, 0.0f));
}

void UFrameBasedMusicMap::SetInitialTempo(float Bpm)
{
	check(!TempoMap.IsEmpty());
	TempoMap[0].SetBpm(Bpm);
}

float UFrameBasedMusicMap::GetInitialTempo() const
{
	return TempoMap.IsEmpty() ? 0.0f : TempoMap[0].Bpm();
}

void UFrameBasedMusicMap::SetInitialTimeSignature(const FFrameBasedTimeSignature& TimeSignature)
{
	check(!BarMap.IsEmpty());
	BarMap[0].TimeSignature = TimeSignature;
}

FFrameBasedTimeSignature UFrameBasedMusicMap::GetInitialTimeSignature() const
{
	return BarMap.IsEmpty() ? FFrameBasedTimeSignature() : BarMap[0].TimeSignature;
}

double UFrameBasedMusicMap::GetFrame(const FMusicalTime& MusicalTime) const
{
	return FrameResolution.AsFrameTime(GetSeconds(MusicalTime)).AsDecimal();
}

double UFrameBasedMusicMap::GetFrame(int32 AtBar) const
{
	return FrameResolution.AsFrameTime(GetSeconds(AtBar)).AsDecimal();
}

FFrameTime UFrameBasedMusicMap::GetFrameTime(const FMusicalTime& MusicalTime) const
{
	return FrameResolution.AsFrameTime(GetSeconds(MusicalTime));
}

FFrameTime UFrameBasedMusicMap::GetFrameTime(int32 AtBar, float AtBeat) const
{
	return FrameResolution.AsFrameTime(GetSeconds(AtBar, AtBeat));
}

double UFrameBasedMusicMap::GetSeconds(const FMusicalTime& MusicalTime) const
{
	if (IsEmpty())
	{
		return 0.0;
	}

	check(MusicalTime.IsValid());

	const FFrameBasedTimeSignaturePoint* TimeSignatureAtFrame = GetTimeSignaturePointForBar(MusicalTime.Bar);

	int32 Tick = TimeSignatureAtFrame->MusicalTimeToTick(MusicalTime);

	const FFrameBasedTempoPoint* TempoAtFrame = GetTempoPointForTick(Tick);

	return TempoAtFrame->TickToSeconds(Tick);
}

double UFrameBasedMusicMap::GetSeconds(int32 AtBar, float AtBeat) const
{
	if (IsEmpty())
	{
		return 0.0;
	}

	const FFrameBasedTimeSignaturePoint* TimeSignatureAtFrame = GetTimeSignaturePointForBar(AtBar);

	int32 Tick = TimeSignatureAtFrame->BarBeatToTick(AtBar, AtBeat);

	const FFrameBasedTempoPoint* TempoAtFrame = GetTempoPointForTick(Tick);

	return TempoAtFrame->TickToSeconds(Tick);
}

FString UFrameBasedMusicMap::MakeBarBeatStringForFrame(double DecimalFrame, FrameBasedMusicMap::EBarBeatFormat BarBeatFormat) const
{
	if (IsEmpty())
	{
		return FString(TEXT("0.0.00"));
	}

	const FFrameBasedTimeSignaturePoint* TimeSignatureAtFrame = GetTimeSignaturePointForFrame(DecimalFrame);
	const FFrameBasedTempoPoint* TempoAtFrame = GetTempoPointForFrame(DecimalFrame);

	return MakeBarBeatString(DecimalFrame, TimeSignatureAtFrame, TempoAtFrame, BarBeatFormat);
}

FString UFrameBasedMusicMap::MakeBarBeatStringForFrameTime(const FFrameTime& Frame, FrameBasedMusicMap::EBarBeatFormat BarBeatFormat) const
{
	return MakeBarBeatStringForFrame(Frame.AsDecimal(), BarBeatFormat);
}

FString UFrameBasedMusicMap::MakeBarBeatStringForMusicalTime(const FMusicalTime& MusicalTime, FrameBasedMusicMap::EBarBeatFormat BarBeatFormat) const
{
	FFrameTime FrameTime = GetFrameTime(MusicalTime);
	return MakeBarBeatStringForFrameTime(FrameTime, BarBeatFormat);
}

FString UFrameBasedMusicMap::MakeBarBeatStringForSeconds(double Seconds, FrameBasedMusicMap::EBarBeatFormat BarBeatFormat) const
{
	return MakeBarBeatStringForFrameTime(FrameResolution.AsFrameTime(Seconds), BarBeatFormat);
}

float UFrameBasedMusicMap::GetTempoForFrame(double DecimalFrame) const
{
	return GetTempoForFrameTime(FFrameTime::FromDecimal(DecimalFrame));
}

float UFrameBasedMusicMap::GetTempoForFrameTime(const FFrameTime& FrameTime) const
{
	return GetTempoForSeconds(FrameResolution.AsSeconds(FrameTime));
}

float UFrameBasedMusicMap::GetTempoForSeconds(double Seconds) const
{
	if (TempoMap.IsEmpty())
	{
		return 0.0f;
	}

	if (Seconds <= 0.0)
	{
		return TempoMap[0].Bpm();
	}

	const FFrameBasedTempoPoint* TempoPoint = GetTempoPointForSeconds(Seconds);

	return TempoPoint->Bpm();
}

FFrameBasedTimeSignature UFrameBasedMusicMap::GetTimeSignatureForFrame(double DecimalFrame) const
{
	const FFrameBasedTimeSignaturePoint* Point = GetTimeSignaturePointForFrame(DecimalFrame);
	return Point ? Point->TimeSignature : FFrameBasedTimeSignature();
}

FFrameBasedTimeSignature UFrameBasedMusicMap::GetTimeSignatureForFrameTime(const FFrameTime& FrameTime) const
{
	const FFrameBasedTimeSignaturePoint* Point = GetTimeSignaturePointForFrameTime(FrameTime);
	return Point ? Point->TimeSignature : FFrameBasedTimeSignature();
}

FFrameBasedTimeSignature UFrameBasedMusicMap::GetTimeSignatureForSeconds(double Seconds) const
{
	const FFrameBasedTimeSignaturePoint* Point = GetTimeSignaturePointForSeconds(Seconds);
	return Point ? Point->TimeSignature : FFrameBasedTimeSignature();
}

const FFrameBasedTimeSignaturePoint* UFrameBasedMusicMap::GetTimeSignaturePointForTick(int32 Tick) const
{
	if (BarMap.IsEmpty())
	{
		return nullptr;
	}

	if (Tick <= 0)
	{
		return &BarMap[0];
	}

	const FFrameBasedTimeSignaturePoint* TimeSignatureAtTick = Algo::FindLastByPredicate(BarMap, [=](FFrameBasedTimeSignaturePoint const& Point) { return Tick >= Point.OnTick; });
	return TimeSignatureAtTick ? TimeSignatureAtTick : &BarMap[0];
}

const FFrameBasedTimeSignaturePoint* UFrameBasedMusicMap::GetTimeSignaturePointForBar(int32 Bar) const
{
	if (BarMap.IsEmpty())
	{
		return nullptr;
	}

	if (Bar <= 0)
	{
		return &BarMap[0];
	}

	const FFrameBasedTimeSignaturePoint* TimeSignatureAtBar = Algo::FindLastByPredicate(BarMap, [=](FFrameBasedTimeSignaturePoint const& Point) { return Bar >= Point.OnBar; });
	return TimeSignatureAtBar ? TimeSignatureAtBar : &BarMap[0];
}

const FFrameBasedTimeSignaturePoint* UFrameBasedMusicMap::GetTimeSignaturePointForFrame(double DecimalFrame) const
{
	if (BarMap.IsEmpty())
	{
		return nullptr;
	}

	if (DecimalFrame <= 0.0)
	{
		return &BarMap[0];
	}

	const FFrameBasedTimeSignaturePoint* TimeSignatureAtBar = Algo::FindLastByPredicate(BarMap, [=](FFrameBasedTimeSignaturePoint const& Point) { return DecimalFrame >= Point.OnFrame; });
	return TimeSignatureAtBar ? TimeSignatureAtBar : &BarMap[0];
}

const FFrameBasedTimeSignaturePoint* UFrameBasedMusicMap::GetTimeSignaturePointForFrameTime(const FFrameTime& Frame) const
{
	return GetTimeSignaturePointForFrame(Frame.AsDecimal());
}

const FFrameBasedTimeSignaturePoint* UFrameBasedMusicMap::GetTimeSignaturePointForSeconds(double Seconds) const
{
	if (BarMap.IsEmpty() || TempoMap.IsEmpty())
	{
		return nullptr;
	}

	if (Seconds <= 0.0)
	{
		return &BarMap[0];
	}

	const FFrameBasedTempoPoint* TempoAtTime = GetTempoPointForSeconds(Seconds);
	double Tick = TempoAtTime->SecondsToTick(Seconds);
	return GetTimeSignaturePointForTick(Tick);
}

const FFrameBasedTempoPoint* UFrameBasedMusicMap::GetTempoPointForTick(int32 Tick) const
{
	if (TempoMap.IsEmpty())
	{
		return nullptr;
	}

	if (Tick <= 0)
	{
		return &TempoMap[0];
	}

	const FFrameBasedTempoPoint* TempoAtTick = Algo::FindLastByPredicate(TempoMap, [=](FFrameBasedTempoPoint const& Point) { return Tick >= Point.OnTick; });
	return TempoAtTick ? TempoAtTick : &TempoMap[0];
}

const FFrameBasedTempoPoint* UFrameBasedMusicMap::GetTempoPointForFrame(double DecimalFrame) const
{
	return GetTempoPointForFrameTime(FFrameTime::FromDecimal(DecimalFrame));
}

const FFrameBasedTempoPoint* UFrameBasedMusicMap::GetTempoPointForFrameTime(const FFrameTime& Frame) const
{
	return GetTempoPointForSeconds(FrameResolution.AsSeconds(Frame));
}

const FFrameBasedTempoPoint* UFrameBasedMusicMap::GetTempoPointForSeconds(double Seconds) const
{
	if (TempoMap.IsEmpty())
	{
		return nullptr;
	}

	if (Seconds <= 0.0)
	{
		return &TempoMap[0];
	}

	float Ms = static_cast<float>(Seconds * 1000.0);
	const FFrameBasedTempoPoint* TempoAtTime = Algo::FindLastByPredicate(TempoMap, [=](FFrameBasedTempoPoint const& Point) { return Ms >= Point.OnMs; });
	return TempoAtTime ? TempoAtTime : &TempoMap[0];
}

FFrameTime UFrameBasedMusicMap::RemapFrameTime(FFrameTime SourceFrameTime, const UFrameBasedMusicMap* OldMap) const
{
	if (IsEmpty())
	{
		return SourceFrameTime;
	}

	FMusicalTime MusicalTime = OldMap->GetMusicalTime(SourceFrameTime);
	const FFrameBasedTimeSignaturePoint* TimeSignaturePoint = GetTimeSignaturePointForBar(MusicalTime.Bar);
	if (TimeSignaturePoint->TicksPerBar() != MusicalTime.TicksPerBar)
	{
		// Time Signature mismatch! Scale bar to bar!
		MusicalTime.TickInBar = static_cast<int32>( static_cast<float>(MusicalTime.TickInBar * TimeSignaturePoint->TicksPerBar()) / static_cast<float>(MusicalTime.TicksPerBar));
	}
	MusicalTime.TicksPerBar = TimeSignaturePoint->TicksPerBar();
	MusicalTime.TicksPerBeat = TimeSignaturePoint->TicksPerBeat();
	return GetFrameTime(MusicalTime);
}

FMusicalTime UFrameBasedMusicMap::BarsToMusicalTime(double BarsFromStart) const
{
	FMusicalTime Result;
	Result.Bar = FMath::FloorToInt32(BarsFromStart);
	double FractionalBar = BarsFromStart - static_cast<double>(Result.Bar);

	const FFrameBasedTimeSignaturePoint* TimeSignaturePoint = GetTimeSignaturePointForBar(Result.Bar);
	Result.TicksPerBar = TimeSignaturePoint->TicksPerBar();
	Result.TicksPerBeat = TimeSignaturePoint->TicksPerBeat();
	Result.TickInBar = FMath::Clamp(FMath::RoundToInt32( static_cast<double>(Result.TicksPerBar) * FractionalBar), 0, Result.TicksPerBar - 1);
	return Result;
}

FMusicalTime UFrameBasedMusicMap::Quantize(const FMusicalTime& MusicalTime, int32 QuantizationInterval, EQuantizeDirection Direction) const
{
	int32 TicksInQuantizationInterval = QuantizationInterval;
	switch (QuantizationInterval)
	{
	case FrameBasedMusicMap::EWholeQuantizationTicks::Bar:
		TicksInQuantizationInterval = MusicalTime.TicksPerBar;
		break;
	case FrameBasedMusicMap::EWholeQuantizationTicks::Beat:
		TicksInQuantizationInterval = MusicalTime.TicksPerBeat;
		break;
	}

	const FFrameBasedTimeSignaturePoint* TimeSignaturePoint = GetTimeSignaturePointForBar(MusicalTime.Bar);

	int32 TotalTicks = TimeSignaturePoint->MusicalTimeToTick(MusicalTime);

	int32 TicksInTimeSignature = TotalTicks - TimeSignaturePoint->OnTick;

	int32 Intervals = 0;
	switch (Direction)
	{
	default:
	case EQuantizeDirection::Nearest:
		Intervals = FMath::RoundToInt32(static_cast<float>(TicksInTimeSignature) / static_cast<float>(TicksInQuantizationInterval));
		break;
	case EQuantizeDirection::Ceiling:
		Intervals = FMath::CeilToInt32(static_cast<float>(TicksInTimeSignature) / static_cast<float>(TicksInQuantizationInterval));
		break;
	case EQuantizeDirection::Floor:
		Intervals = FMath::FloorToInt32(static_cast<float>(TicksInTimeSignature) / static_cast<float>(TicksInQuantizationInterval));
		break;
	}

	int32 QuantizedTicksInTimeSignature = Intervals * TicksInQuantizationInterval;

	int32 FinalTick = TimeSignaturePoint->OnTick + QuantizedTicksInTimeSignature;

	TimeSignaturePoint = GetTimeSignaturePointForTick(FinalTick);

	return TimeSignaturePoint->TickToMusicalTime(FinalTick);
}

FMusicalTime UFrameBasedMusicMap::Add(const FMusicalTime& MusicalTime, int32 QuantizationInterval) const
{
	const FFrameBasedTimeSignaturePoint* OriginalTimeSignature = GetTimeSignaturePointForBar(MusicalTime.Bar);
	int32 AbsoluteTick = OriginalTimeSignature->MusicalTimeToTick(MusicalTime);
	if (FMath::Abs(QuantizationInterval) == FrameBasedMusicMap::EWholeQuantizationTicks::Bar)
	{
		AbsoluteTick += (QuantizationInterval < 0) ? MusicalTime.TicksPerBar : -MusicalTime.TicksPerBar;
	}
	else if (FMath::Abs(QuantizationInterval) == FrameBasedMusicMap::EWholeQuantizationTicks::Beat)
	{
		AbsoluteTick += (QuantizationInterval < 0) ? MusicalTime.TicksPerBeat : -MusicalTime.TicksPerBeat;
	}
	else
	{
		AbsoluteTick += QuantizationInterval;
	}
	const FFrameBasedTimeSignaturePoint* NewTimeSignature = GetTimeSignaturePointForTick(AbsoluteTick);
	return NewTimeSignature->TickToMusicalTime(AbsoluteTick);
}

void UFrameBasedMusicMap::AddTimeSignature(int32 AtTick, int32 AtBar, int16 Numerator, int16 Denominator)
{
	if (ensure(!BarMap.IsEmpty() || AtTick == 0))
	{
		if (ensure(AtTick == 0 || BarMap.Last().OnTick < AtTick))
		{
			BarMap.Add(FFrameBasedTimeSignaturePoint({Numerator, Denominator}, AtBar, AtTick, GetFrame(AtBar)));
		}
	}
}

void UFrameBasedMusicMap::AddTempo(int32 AtTick, float AtMs, float Bpm)
{
	if (ensure(TempoMap.IsEmpty() || AtTick >= TempoMap.Last().OnTick))
	{
		float ExpectedMs = TempoMap.IsEmpty() ? 0.0f : static_cast<float>(TempoMap.Last().TickToSeconds(static_cast<double>(AtTick)) * 1000.0);
		TempoMap.Add(FFrameBasedTempoPoint(Bpm, AtTick, ExpectedMs));
	}
}

TArray<FSubdivisionPoint> UFrameBasedMusicMap::GatherSubdivisonsForTimespan(const FFrameTime& Start, const FFrameTime& End, const FFrameTime& MinSpacing, int32 QuantizationInterval) const
{
	TArray<FSubdivisionPoint> Result;

	FMusicalTime StartMusicalTime = Quantize(GetMusicalTime(Start), QuantizationInterval, EQuantizeDirection::Ceiling);
	FMusicalTime EndMusicalTime = Quantize(GetMusicalTime(End), QuantizationInterval, EQuantizeDirection::Floor);

	if (StartMusicalTime >= EndMusicalTime)
	{
		return Result;
	}


	Result.Add(MakeSubdivisionPoint(StartMusicalTime));
	FFrameTime LastEntryFrameTime = GetFrameTime(StartMusicalTime);
	int32 LastBarNumber = StartMusicalTime.Bar;
	StartMusicalTime = Add(StartMusicalTime, QuantizationInterval);
	if (StartMusicalTime.Bar != LastBarNumber)
	{
		StartMusicalTime.TickInBar = 0;
		LastBarNumber = StartMusicalTime.Bar;
	}
	while (StartMusicalTime <= EndMusicalTime)
	{
		FFrameTime ThisEntryFrameTime = GetFrameTime(StartMusicalTime);
		if ((ThisEntryFrameTime - LastEntryFrameTime) < MinSpacing)
		{
			if (StartMusicalTime.TickInBar == 0)
			{
				// This is a downbeat. We are too close to the last, BUT we 
				// take precedence. So blow away the last...
				Result.Pop(EAllowShrinking::No);
			}
			else
			{
				StartMusicalTime = Add(StartMusicalTime, QuantizationInterval);
				if (StartMusicalTime.Bar != LastBarNumber)
				{
					StartMusicalTime.TickInBar = 0;
					LastBarNumber = StartMusicalTime.Bar;
				}
				continue;
			}
		}
		Result.Add(MakeSubdivisionPoint(StartMusicalTime));
		LastEntryFrameTime = GetFrameTime(StartMusicalTime);
		StartMusicalTime = Add(StartMusicalTime, QuantizationInterval);
		if (StartMusicalTime.Bar != LastBarNumber)
		{
			StartMusicalTime.TickInBar = 0;
			LastBarNumber = StartMusicalTime.Bar;
		}
	}
	
	return Result;
}

FMusicalTime UFrameBasedMusicMap::GetMusicalTime(const FFrameTime& FrameTime) const
{
	if (IsEmpty())
	{
		return FMusicalTime();
	}

	const FFrameBasedTimeSignaturePoint* TimeSignatureAtFrame = GetTimeSignaturePointForFrameTime(FrameTime);
	const FFrameBasedTempoPoint* TempoAtFrame = GetTempoPointForFrameTime(FrameTime);

	double Seconds = FrameResolution.AsSeconds(FrameTime);
	float Tick = TempoAtFrame->SecondsToTick(Seconds);
	return TimeSignatureAtFrame->TickToMusicalTime(Tick);
}

FSubdivisionPoint UFrameBasedMusicMap::MakeSubdivisionPoint(const FMusicalTime& MusicalTime) const
{
	FSubdivisionPoint Result;
	Result.MusicalTime = MusicalTime;
	Result.FrameTime = GetFrameTime(MusicalTime);
	Result.PrettyString = MakeBarBeatStringForMusicalTime(MusicalTime, FrameBasedMusicMap::EBarBeatFormat::Position);
	return Result;
}

FString UFrameBasedMusicMap::MakeBarBeatString(double DecimalFrame, const FFrameBasedTimeSignaturePoint* TimeSignature, const FFrameBasedTempoPoint* Tempo, FrameBasedMusicMap::EBarBeatFormat BarBeatFormat) const
{
	double Seconds = FrameResolution.AsSeconds(FFrameTime::FromDecimal(DecimalFrame));
	float Tick = Tempo->SecondsToTick(Seconds);
	FMusicalTime MusicalTime = TimeSignature->TickToMusicalTime(Tick);
	// for display to users... bars and beats are 1 based!
	MusicalTime.Bar += (BarBeatFormat == FrameBasedMusicMap::EBarBeatFormat::Position ? 1 : 0);
	double BeatAsDouble = FMath::RoundToDouble((MusicalTime.BeatInBar() + (BarBeatFormat == FrameBasedMusicMap::EBarBeatFormat::Position ? 1.0f : 0.0f)) * 100.0f);
	if (BeatAsDouble >= ((TimeSignature->TimeSignature.Numerator + (BarBeatFormat == FrameBasedMusicMap::EBarBeatFormat::Position ? 1 : 0)) * 100))
	{
		MusicalTime.Bar++;
		BeatAsDouble = BarBeatFormat == FrameBasedMusicMap::EBarBeatFormat::Position ? 100.0 : 0.0;
	}
	return FString::Printf(TEXT("%d.%.2f"), MusicalTime.Bar, BeatAsDouble / 100.0);
}
#undef LOCTEXT_NAMESPACE
