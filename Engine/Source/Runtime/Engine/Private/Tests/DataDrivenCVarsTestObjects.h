// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "DataDrivenCVarsTestObjects.generated.h"

/**
 * Receives UDataDrivenCVarEngineSubsystem::OnDataDrivenCVarDelegate broadcasts for the data driven cvar automation tests.
 * A dynamic multicast delegate can only bind to a UFUNCTION, so lambdas are not an option.
 */
UCLASS()
class UDataDrivenCVarsTestListener : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION()
	void OnDataDrivenCVarChanged(FString CVarName)
	{
		ChangedCVarNames.Add(CVarName);
	}

	/** Every cvar name received, in broadcast order (one entry per broadcast) */
	TArray<FString> ChangedCVarNames;
};
