// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Misc/CoreMiscDefines.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "TakeRecorderRelevancyRuleSet.generated.h"

class UTakeRecorderRelevancyEvaluator;

/**
 * The evaluators of one rule set, as authored on a source or a rule set actor. An object is relevant to a rule set only if every
 * evaluator accepts it. A monitor runs it as an active rule set, and creates it from a FTakeRecorderRelevancyRuleSetDefinition.
 */
USTRUCT(meta = (DevelopmentStatus = "Experimental"))
struct UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") FTakeRecorderRelevancyRuleSet
{
	GENERATED_BODY()

	/** Evaluators that must all accept an object for it to be relevant to this rule set. */
	UPROPERTY(EditAnywhere, Instanced, Category = "Relevancy", meta = (ShowInnerProperties))
	TArray<TObjectPtr<UTakeRecorderRelevancyEvaluator>> Evaluators;

	/** True for a rule set that was asked for but could not be found. It accepts nothing, and still counts as a rule set that can contribute. */
	bool bUnresolved = false;
};
