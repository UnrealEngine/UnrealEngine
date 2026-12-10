// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Misc/CoreMiscDefines.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPtr.h"

#include "TakeRecorderRelevancyRuleSetDefinition.generated.h"

#define UE_API TAKESCORE_API

class UObject;
class UTakeRecorderRelevancyEvaluator;

/** Describes an evaluator to create: its class and the settings the created evaluator starts with. Used by project defaults, rule set templates and the actors placed from them. */
USTRUCT(meta = (DevelopmentStatus = "Experimental"))
struct UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") FTakeRecorderRelevancyEvaluatorDefinition
{
	GENERATED_BODY()

	/** Class of the evaluator to add. Soft, so a Blueprint evaluator is loaded only when an evaluator is created from this entry. */
	UPROPERTY(EditAnywhere, Category = "Relevancy")
	TSoftClassPtr<UTakeRecorderRelevancyEvaluator> EvaluatorClass;

	/** Initial settings of the evaluator: one entry per property of EvaluatorClass that can be edited per instance. */
	UPROPERTY(EditAnywhere, Category = "Relevancy", meta = (FixedLayout, ShowOnlyInnerProperties))
	FInstancedPropertyBag Settings;

	/** Makes Settings hold the settings of EvaluatorClass, keeping the values of those it already holds. */
	UE_API void SyncSettingsLayout();

	/**
	 * Creates an evaluator from this entry.
	 *
	 * @param InOuter	Outer of the new evaluator.
	 * @return The evaluator with the entry's settings applied, or null if the class is not set or cannot be loaded. Logs a warning if the class is set but cannot be loaded.
	 */
	UE_API UTakeRecorderRelevancyEvaluator* CreateEvaluator(UObject* InOuter) const;
};

/** Describes a rule set to create: the evaluators it starts with. An object is relevant to the rule set only if every evaluator accepts it. */
USTRUCT(meta = (DevelopmentStatus = "Experimental"))
struct UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") FTakeRecorderRelevancyRuleSetDefinition
{
	GENERATED_BODY()

	/** Evaluators the rule set starts with, each with its initial settings. */
	UPROPERTY(EditAnywhere, Category = "Relevancy")
	TArray<FTakeRecorderRelevancyEvaluatorDefinition> Evaluators;
};

#undef UE_API
