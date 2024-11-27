// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Variants/MovieSceneTimeWarpGetter.h"
#include "MovieSceneMusicTimeTransform.generated.h"

namespace MusicTimeTransform { class UScopedMapLock; }

class UMovieSceneMusicalClock;

/**
 * A time-warp defined as a mapping between two musical sequences.
 */
 UCLASS(MinimalAPI, DisplayName="Music Time Transform")
class UMovieSceneMusicTimeTransform : public UMovieSceneTimeWarpGetter
{
public:

	GENERATED_BODY()

	UMovieSceneMusicTimeTransform();

	void Initialize(UMovieSceneMusicalClock* Outer, UMovieSceneMusicalClock* Inner, FFrameTime InOffset);

	/* Begin UMovieSceneTimeWarpGetter Implementation */
	FFrameTime RemapTime(FFrameTime In) const override;
	TOptional<FFrameTime> InverseRemapTimeCycled(FFrameTime InValue, FFrameTime InTimeHint, const UE::MovieScene::FInverseTransformTimeParams& Params) const override;
	TRange<FFrameTime> ComputeTraversedHull(const TRange<FFrameTime>& Range) const override;
	bool InverseRemapTimeWithinRange(FFrameTime InTime, FFrameTime RangeStart, FFrameTime RangeEnd, const TFunctionRef<bool(FFrameTime)>& VisitorCallback) const override;
	void InitializeDefaults() override;
	void ScaleBy(double UnwarpedScaleFactor) override;
	UE::MovieScene::ETimeWarpChannelDomain GetDomain() const override;
	/* End UMovieSceneTimeWarpGetter Implementation */

private:
	friend class MusicTimeTransform::UScopedMapLock;

	UPROPERTY(transient)
	TWeakObjectPtr<UMovieSceneMusicalClock> OuterClock;

	UPROPERTY(transient)
	TWeakObjectPtr<UMovieSceneMusicalClock> InnerClock;

	double ScaleFactor = 1.0;

	FFrameTime Offset;

	FFrameTime RemapTime_Internal(const MusicTimeTransform::UScopedMapLock& MapLock, FFrameTime In) const;
};