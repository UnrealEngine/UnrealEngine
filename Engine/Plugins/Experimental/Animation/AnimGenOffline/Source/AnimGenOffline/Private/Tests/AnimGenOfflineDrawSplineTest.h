// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tests/AnimGenOfflineRegressionFixtures.h"
#include "AnimGenOfflineDrawSplineTest.generated.h"

UCLASS(Hidden, Transient)
class UAnimGenOfflineDrawSplineTestGenerator : public UAnimGenOfflineRegressionGenerator
{
	GENERATED_BODY()

public:
	virtual FMovieSceneAudioTriggerChannel* GetTargetTransformChannel() override
	{
		return &TargetTransformChannel;
	}

	virtual bool GetSupportsEndEffectorTargets() const override
	{
		return true;
	}

	virtual FMovieSceneAudioTriggerChannel* GetEffectorTargetChannel(EAnimGenOfflineEffector Effector) override
	{
		return EffectorTargetChannels.Find(Effector);
	}

	virtual bool GetSupportsMovementSource() const override
	{
		return true;
	}

	UPROPERTY()
	FMovieSceneAudioTriggerChannel TargetTransformChannel;

	UPROPERTY()
	TMap<EAnimGenOfflineEffector, FMovieSceneAudioTriggerChannel> EffectorTargetChannels;

};
