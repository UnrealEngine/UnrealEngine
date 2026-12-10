// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "TakeRecorderRelevancyContext.generated.h"

class UObject;
class UWorld;
struct FTakeRecorderRelevancyEvaluatorState;

/** Input to a single-object relevancy query. */
USTRUCT(BlueprintType, meta = (DevelopmentStatus = "Experimental"))
struct UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") FTakeRecorderRelevancyContext
{
	GENERATED_BODY()

	/** The object being tested for relevancy. */
	UPROPERTY(BlueprintReadOnly, Category = "Relevancy")
	TObjectPtr<const UObject> TargetObject = nullptr;

	/** World the object is being tested in. Null for a one-off query outside a monitor. */
	UPROPERTY(BlueprintReadOnly, Category = "Relevancy")
	TObjectPtr<UWorld> World = nullptr;

	/** State the evaluator created for the monitor running the query. Null for a one-off query outside a monitor. */
	const FTakeRecorderRelevancyEvaluatorState* State = nullptr;
};
