// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimNotifyQueue.h"

#include "UAFNotifyDispatchEntry.generated.h"

class UAnimSequenceBase;

// A notify proucded by anim node update, along with info needed for filtering / payload generation.
USTRUCT()
struct FUAFNotifyDispatchEntry
{
	GENERATED_BODY()

	// The engine notify event reference being dispatched.
	UPROPERTY()
	FAnimNotifyEventReference Ref;

	// Total weight of the node that produced this notify. Used by HighestWeight filtering.
	UPROPERTY()
	float Weight = 1.0f;

	// Whether associated node is blending out. Used by MostRecentlyActive filtering.
	UPROPERTY()
	bool bIsBlendingOut = false;

	// The animation sequence the notify came from. Used for Debounce filtering.
	UPROPERTY()
	TObjectPtr<const UAnimSequenceBase> SourceAnim = nullptr;
};
