// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"

class UClass;
class UTakeRecorderRelevancyEvaluator;

namespace UE::TakesCore
{

/** Which of a monitor's candidates an evaluator can judge. */
enum class ETakeRecorderRelevancyCoverage : uint8
{
	/** Every candidate. The evaluator judges them all. */
	All,

	/** Only some candidates. The evaluator judges those of its classes, and the rest pass it. */
	Some,

	/** No candidate. The monitor skips the evaluator. */
	None
};

/**
 * @param InCandidateClasses	Classes every candidate of a monitor is one of. Empty means UObject.
 * @param InEvaluatorClasses	Classes an evaluator judges. Empty means UObject.
 * @return Which of the candidates the evaluator can judge.
 */
ETakeRecorderRelevancyCoverage GetCoverage(TConstArrayView<const UClass*> InCandidateClasses, TConstArrayView<const UClass*> InEvaluatorClasses);

/**
 * Gets the classes an evaluator judges, without null entries.
 *
 * @param InEvaluator	The evaluator.
 * @param OutClasses	Receives the classes.
 */
void GetEvaluatorCandidateClasses(const UTakeRecorderRelevancyEvaluator& InEvaluator, TArray<const UClass*>& OutClasses);

} // namespace UE::TakesCore
