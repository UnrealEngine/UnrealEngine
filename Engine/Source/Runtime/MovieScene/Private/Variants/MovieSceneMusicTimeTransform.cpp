// Copyright Epic Games, Inc. All Rights Reserved.

#include "Variants/MovieSceneMusicTimeTransform.h"
#include "FrameBasedMusicMap.h"
#include "MovieScene.h"

DEFINE_LOG_CATEGORY_STATIC(LogMusicTimeRemap, Log, All);

namespace MusicTimeTransform
{
	class UScopedMapLock
	{
	public:
		UScopedMapLock(const UMovieSceneMusicTimeTransform& Transform)
		{
			TStrongObjectPtr<UMovieScene> OuterScene = Transform.OuterMusicMapOwner.Pin();
			TStrongObjectPtr<UMovieScene> InnerScene = Transform.InnerMusicMapOwner.Pin();
			OuterMap = OuterScene ? TStrongObjectPtr<const UFrameBasedMusicMap>(OuterScene->GetMusicMap()) : nullptr;
			InnerMap = InnerScene ? TStrongObjectPtr<const UFrameBasedMusicMap>(InnerScene->GetMusicMap()) : nullptr;
		}

		operator bool() const
		{
			return OuterMap && InnerMap;
		}

		TStrongObjectPtr<const UFrameBasedMusicMap> OuterMap;
		TStrongObjectPtr<const UFrameBasedMusicMap> InnerMap;
	};
}

UMovieSceneMusicTimeTransform::UMovieSceneMusicTimeTransform()
{
}

void UMovieSceneMusicTimeTransform::Initialize(UMovieScene* Outer, UMovieScene* Inner, FFrameTime InOffset)
{
	OuterMusicMapOwner = TWeakObjectPtr<UMovieScene>(Outer);
	InnerMusicMapOwner = TWeakObjectPtr<UMovieScene>(Inner);
	Offset = InOffset;
}

void UMovieSceneMusicTimeTransform::InitializeDefaults()
{
	ScaleFactor = 1.0;
	OuterMusicMapOwner = nullptr;
	InnerMusicMapOwner = nullptr;
}

TRange<FFrameTime> UMovieSceneMusicTimeTransform::ComputeTraversedHull(const TRange<FFrameTime>& Range) const
{
	TRange<FFrameTime> Result = Range;

	MusicTimeTransform::UScopedMapLock MapLock(*this);

	if (!MapLock)
	{
		if (Range.GetLowerBound().IsClosed())
		{
			Result.SetLowerBoundValue(Range.GetLowerBoundValue() - Offset);
		}
		if (Range.GetUpperBound().IsClosed())
		{
			Result.SetUpperBoundValue(Range.GetUpperBoundValue() - Offset);
		}
		return Result;
	}

	// These can't be null if CanMapTime returns true!
	FMusicalTime OuterPositionAtOffset = MapLock.OuterMap->GetMusicalTime(Offset);
	
	if (Range.GetLowerBound().IsClosed())
	{
		Result.SetLowerBoundValue(RemapTime_Internal(MapLock, Range.GetLowerBoundValue()));
	}
	if (Range.GetUpperBound().IsClosed())
	{
		Result.SetUpperBoundValue(RemapTime_Internal(MapLock, Range.GetUpperBoundValue()));
	}

	return Result;
}

FFrameTime UMovieSceneMusicTimeTransform::RemapTime(FFrameTime In) const
{
	MusicTimeTransform::UScopedMapLock MapLock(*this);
	if (!MapLock)
	{
		return In;
	}

	return RemapTime_Internal(MapLock, In);
}

TOptional<FFrameTime> UMovieSceneMusicTimeTransform::InverseRemapTimeCycled(FFrameTime InValue, FFrameTime InTimeHint, const UE::MovieScene::FInverseTransformTimeParams& Params) const
{
	MusicTimeTransform::UScopedMapLock MapLock(*this);
	if (!MapLock)
	{
		return TOptional<FFrameTime>(InValue + Offset);
	}

	FMusicalTime OuterPositionAtOffset = MapLock.OuterMap->GetMusicalTime(Offset);
	FMusicalTime InnerMusicalTime = MapLock.InnerMap->GetMusicalTime(InValue);

	double OuterBarAtOffset = OuterPositionAtOffset.FractionalBar();
	double InnerBar = InnerMusicalTime.FractionalBar();

	double OuterBarAtInValue = OuterBarAtOffset + InnerBar;

	FMusicalTime OuterPositionAtInValue = MapLock.OuterMap->BarsToMusicalTime(OuterBarAtInValue);
	FFrameTime Result = FFrameRate::TransformTime(MapLock.OuterMap->GetFrameTime(OuterPositionAtInValue) - Offset, MapLock.OuterMap->FrameResolution, MapLock.InnerMap->FrameResolution);
/*
	UE_LOG(LogMusicTimeRemap, Log, TEXT("InFrame: %f, InTimeHint: %f, OuterMusicalPosAtStart: %s, InnerMusicalPos: %s, OuterMusicalPos: %s, Result Frame: %f"), 
		InValue.AsDecimal(),
		InTimeHint.AsDecimal(),
		*MapLock.OuterMap->MakeBarBeatStringForMusicalTime(OuterPositionAtOffset, FrameBasedMusicMap::EBarBeatFormat::Position),
		*MapLock.InnerMap->MakeBarBeatStringForMusicalTime(InnerMusicalTime, FrameBasedMusicMap::EBarBeatFormat::Position),
		*MapLock.OuterMap->MakeBarBeatStringForMusicalTime(OuterPositionAtInValue, FrameBasedMusicMap::EBarBeatFormat::Position),
		Result.AsDecimal()
		);
*/
	return TOptional<FFrameTime>(Result);
}

bool UMovieSceneMusicTimeTransform::InverseRemapTimeWithinRange(FFrameTime InTime, FFrameTime RangeStart, FFrameTime RangeEnd, const TFunctionRef<bool(FFrameTime)>& VisitorCallback) const
{
	MusicTimeTransform::UScopedMapLock MapLock(*this);
	if (!MapLock)
	{
		return  VisitorCallback(InTime + Offset);
	}

	FMusicalTime OuterPositionAtOffset = MapLock.OuterMap->GetMusicalTime(Offset);
	FMusicalTime InnerMusicalTime = MapLock.InnerMap->GetMusicalTime(InTime);

	double OuterBarAtOffset = OuterPositionAtOffset.FractionalBar();
	double InnerBar = InnerMusicalTime.FractionalBar();

	double OuterBarAtInValue = OuterBarAtOffset + InnerBar;

	FMusicalTime OuterPositionAtInValue = MapLock.OuterMap->BarsToMusicalTime(OuterBarAtInValue);
	FFrameTime Result = FFrameRate::TransformTime(MapLock.OuterMap->GetFrameTime(OuterPositionAtInValue) - Offset, MapLock.OuterMap->FrameResolution, MapLock.InnerMap->FrameResolution);
/*
	UE_LOG(LogMusicTimeRemap, Log, TEXT("InTime: %f, OuterMusicalPosAtStart: %s, InnerMusicalPos: %s, OuterMusicalPos: %s, Result Frame: %f"),
		InTime.AsDecimal(),
		*MapLock.OuterMap->MakeBarBeatStringForMusicalTime(OuterPositionAtOffset, FrameBasedMusicMap::EBarBeatFormat::Position),
		*MapLock.InnerMap->MakeBarBeatStringForMusicalTime(InnerMusicalTime, FrameBasedMusicMap::EBarBeatFormat::Position),
		*MapLock.OuterMap->MakeBarBeatStringForMusicalTime(OuterPositionAtInValue, FrameBasedMusicMap::EBarBeatFormat::Position),
		Result.AsDecimal()
	);
*/
	return VisitorCallback(Result);
}

void UMovieSceneMusicTimeTransform::ScaleBy(double UnwarpedScaleFactor)
{
	ScaleFactor = UnwarpedScaleFactor;
}

UE::MovieScene::ETimeWarpChannelDomain UMovieSceneMusicTimeTransform::GetDomain() const
{
	return UE::MovieScene::ETimeWarpChannelDomain::PlayRate;
}

FFrameTime UMovieSceneMusicTimeTransform::RemapTime_Internal(const MusicTimeTransform::UScopedMapLock& MapLock, FFrameTime In) const
{
	check(MapLock);
	FMusicalTime OuterMusicalTimeAtClipStart = MapLock.OuterMap->GetMusicalTime(Offset);
	FFrameTime   OuterFrameAtIn = Offset + FFrameRate::TransformTime(In, MapLock.InnerMap->FrameResolution, MapLock.OuterMap->FrameResolution);
	FMusicalTime OuterMusicalTimeAtIn = MapLock.OuterMap->GetMusicalTime(OuterFrameAtIn);
	double BarsFromPositionToStart = OuterMusicalTimeAtIn - OuterMusicalTimeAtClipStart;
	FMusicalTime InnerMusicalTimeAtIn = MapLock.InnerMap->BarsToMusicalTime(BarsFromPositionToStart);
	FFrameTime InnerFrameAtIn = MapLock.InnerMap->GetFrameTime(InnerMusicalTimeAtIn);
	return InnerFrameAtIn;
}

