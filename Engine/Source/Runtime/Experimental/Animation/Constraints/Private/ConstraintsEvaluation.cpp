// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ConstraintsEvaluation.h"

#include "ConstraintsManager.h"
#include "Transform/TransformableHandleUtils.h"
#include "Transform/TransformConstraint.h"

namespace UE::Anim::Constraints
{

void EvaluateConstraints(TConstArrayView<TWeakObjectPtr<UTickableConstraint>> InConstraints)
{
	FSequentialConstraintsEvaluator Evaluator;
	for (const TWeakObjectPtr<UTickableConstraint>& Constraint : InConstraints)
	{
		if (Constraint.IsValid())
		{
			Evaluator.DoEvaluate(Constraint.Get());
		}
	}
}
	
}

FSequentialConstraintsEvaluator::FSequentialConstraintsEvaluator(USceneComponent* InInitialComponent)
	: LastMarkedForEvaluation(InInitialComponent)
{}

void FSequentialConstraintsEvaluator::DoEvaluate(UTickableConstraint* InConstraint, const FConstraintTickFunction* InConstraintTickFunction)
{
	const bool bIsConstraintActive = InConstraint && InConstraint->IsFullyActive();
	if (!bIsConstraintActive)
	{
		return;
	}
	
	if (InConstraintTickFunction)
	{
		if (!InConstraintTickFunction->IsTickFunctionRegistered() || !InConstraintTickFunction->IsTickFunctionEnabled())
		{
			return;
		}
	}
	
	if (UTickableTransformConstraint* TransformConstraint = Cast<UTickableTransformConstraint>(InConstraint))
	{
		bool bMarkParentForEvaluation = false;
		if (USceneComponent* Component = TransformableHandleUtils::GetTarget<USceneComponent>(TransformConstraint->ParentTRSHandle))
		{
			if (Component != LastMarkedForEvaluation)
			{
				bMarkParentForEvaluation = true;
				LastMarkedForEvaluation = Component;
			}
		}
		InConstraint->Evaluate(bMarkParentForEvaluation);
	}
	else
	{
		static constexpr bool bMarkParentForEvaluation = true;
		InConstraint->Evaluate(bMarkParentForEvaluation);	
	}
}

