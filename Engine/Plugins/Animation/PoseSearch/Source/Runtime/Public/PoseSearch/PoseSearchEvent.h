// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameplayTagContainer.h"
#include "PoseSearchEvent.generated.h"

USTRUCT(Experimental, BlueprintType, Category="Animation|Pose Search")
struct FPoseSearchEvent
{
	GENERATED_BODY()

	bool IsValid() const
	{
		// maybe we should check if TimeToEvent >= 0?
		return EventTag.IsValid();
	}

	void Reset()
	{
		EventTag = FGameplayTag();
		TimeToEvent = 0.f;
	}

	// Tag identifying this event
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=State)
	FGameplayTag EventTag;

	// Time in seconds until this event occurs
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=State)
	float TimeToEvent = 0.f;
};
