// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Features/IModularFeature.h"
#include "Templates/SubclassOf.h"
#include "UObject/NameTypes.h"

class UObject;

/**
 * Modular feature: lets a plugin contribute the Take Recorder relevancy evaluators that the player relevancy rule set
 * Gameplay Capture creates starts with, without GameplayCaptureTools taking any dependency on the contributing plugin.
 *
 * GameplayCaptureTools collects the classes from every registered provider. An object is relevant to the rule set only if
 * every evaluator accepts it.
 */
class IGameplayCapturePlayerRelevancyEvaluatorProvider : public IModularFeature
{
public:
	virtual ~IGameplayCapturePlayerRelevancyEvaluatorProvider() = default;

	/** Stable name used to register and look up this modular feature. */
	static FName GetFeatureName()
	{
		static const FName Name("GameplayCapturePlayerRelevancyEvaluatorProvider");
		return Name;
	}

	/**
	 * Append the evaluator classes to add to the player relevancy rule set.
	 *
	 * @param OutEvaluatorClasses	Receives the classes. Each must derive from UTakeRecorderRelevancyEvaluator and be non-abstract, as
	 *								the collector skips any that do not. Declared as UObject so this interface needs no dependency on Takes.
	 */
	virtual void GetPlayerRelevancyEvaluatorClasses(TArray<TSubclassOf<UObject>>& OutEvaluatorClasses) const = 0;
};
