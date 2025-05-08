// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EvaluationVM/EvaluationTask.h"

#include "ConvertRotationsToLocalSpace.generated.h"

USTRUCT()
struct ANIMNEXTANIMGRAPH_API FAnimNextConvertRotationsToLocalSpaceTask : public FAnimNextEvaluationTask
{
	GENERATED_BODY()

	DECLARE_ANIM_EVALUATION_TASK(FAnimNextConvertRotationsToLocalSpaceTask)

	static FAnimNextConvertRotationsToLocalSpaceTask Make(const int32 NumPoses);

	virtual void Execute(UE::AnimNext::FEvaluationVM& VM) const override;

private:
	// The number of poses on the stack to convert
	UPROPERTY(VisibleAnywhere, Category = Properties)
	int32 NumPoses = 0;
};