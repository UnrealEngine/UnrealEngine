// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ContainersFwd.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UTickableConstraint;
struct FConstraintTickFunction;
class USceneComponent;

#define UE_API CONSTRAINTS_API

/**
 * FSequentialConstraintsEvaluator provides a sequential constraint evaluation scheme, ensuring that parents are marked for evaluation only if necessary.
 */

struct FSequentialConstraintsEvaluator 
{
	FSequentialConstraintsEvaluator(USceneComponent* InInitialComponent = nullptr);
	void DoEvaluate(UTickableConstraint* InConstraint, const FConstraintTickFunction* InConstraintTickFunction = nullptr);
	
private:
	USceneComponent* LastMarkedForEvaluation = nullptr;
};

namespace UE::Anim::Constraints
{
	/* Whether the fast sequential evaluation is enabled. */
	UE_DEPRECATED(5.9, "UseFastEvaluation is deprecated and no longer used (enabled by default).")
	inline bool UseFastEvaluation() { return true; }

	/* Evaluate all the constraints sequentially. */
	void UE_API EvaluateConstraints(TConstArrayView<TWeakObjectPtr<UTickableConstraint>> InConstraints);
}

#undef UE_API