// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tests/AnimGenOfflineRegressionFixtures.h"
#include "AnimGenOfflineCharacterPipelineTest.generated.h"

UCLASS(Hidden, Transient)
class UAnimGenOfflinePipelineTestGenerator : public UAnimGenOfflineRegressionGenerator
{
	GENERATED_BODY()

public:
	virtual FName GetEffectorBoneName(EAnimGenOfflineEffector Effector) const override
	{
		return Effector == EAnimGenOfflineEffector::Hips ? FName("pelvis") : NAME_None;
	}
};
