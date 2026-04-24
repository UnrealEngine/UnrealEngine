// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanMassUAFAnimDesc.generated.h"

/**
 * Native struct used to pipe data from Mass Instance -> UAF animation system.
 */
USTRUCT(BlueprintType)
struct FUAFMassAnimDesc
{
	GENERATED_BODY()

	// @TODO: Populate this from ISKM transform provider data
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = Mass)
	TObjectPtr<class UAnimSequence> AnimSequence = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = Mass)
	int32 AnimSequenceIndex = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = Mass)
	float Position = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = Mass)
	float Significance = 0.0f;

	// This can be used by animation to fire reset events and all kinds of other logic that's needed for a clean swap.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mass)
	bool JustSwapped = false;
};
