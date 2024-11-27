// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Misc/FrameRate.h"

struct FFrameNumber;
struct FFrameTime;
class UMovieScene;

namespace UE::MovieScene
{

struct IRetimingInterface
{
	virtual ~IRetimingInterface() {}

	MOVIESCENE_API FFrameNumber RemapTime(FFrameNumber InTime) const;

	virtual double GetScale() const = 0;
	virtual FFrameTime RemapTime(FFrameTime InTime) const = 0;

	virtual TUniquePtr<IRetimingInterface> RecurseInto(UMovieScene* InMovieScene) const = 0;

	virtual void Begin(UMovieScene* InMovieScene) const = 0;
	virtual void End(UMovieScene* InMovieScene) const = 0;
};


struct MOVIESCENE_API FFrameRateRetiming : IRetimingInterface
{
	FFrameRate SourceRate;
	FFrameRate DestinationRate;

	FFrameRateRetiming(FFrameRate InSourceRate, FFrameRate InDestinationRate);

	virtual double GetScale() const override;
	virtual FFrameTime RemapTime(FFrameTime InTime) const override;

	virtual TUniquePtr<IRetimingInterface> RecurseInto(UMovieScene* InMovieScene) const override;

	virtual void Begin(UMovieScene* InMovieScene) const override;
	virtual void End(UMovieScene* InMovieScene) const override;
};


} // namespace UE::MovieScene