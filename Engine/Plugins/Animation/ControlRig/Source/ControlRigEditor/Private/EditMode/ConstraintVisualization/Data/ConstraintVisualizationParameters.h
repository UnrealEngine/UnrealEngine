// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Color.h"
#include "ConstraintVisualizationParameters.generated.h"

/** User-configurable appearance of the in-viewport constraint visualization (dots on parent / child joined by a line). */
USTRUCT()
struct FControlRigEditor_ConstraintVisualizationParameters
{
	GENERATED_BODY()

	/** Size of the dot drawn at the constraint's parent. */
	UPROPERTY(EditAnywhere, Category = "Constraint Visualization")
	float ParentDotSize = 12.f;

	/** Size of the dot drawn at the constraint's child. */
	UPROPERTY(EditAnywhere, Category = "Constraint Visualization")
	float ChildDotSize = 12.f;

	/** Thickness of the line joining the parent and child. */
	UPROPERTY(EditAnywhere, Category = "Constraint Visualization")
	float LineThickness = 2.f;

	/** Color of the dot drawn at the constraint's parent. */
	UPROPERTY(EditAnywhere, Category = "Constraint Visualization")
	FLinearColor ParentColor = FLinearColor(0.2f, 0.6f, 1.f);

	/** Color of the dot drawn at the constraint's child. */
	UPROPERTY(EditAnywhere, Category = "Constraint Visualization")
	FLinearColor ChildColor = FLinearColor(1.f, 0.6f, 0.2f);

	/** Color of the joining line when the constraint is not highlighted. */
	UPROPERTY(EditAnywhere, Category = "Constraint Visualization")
	FLinearColor LineColor = FLinearColor::White;

	/** Color of the joining line when the constraint is highlighted. */
	UPROPERTY(EditAnywhere, Category = "Constraint Visualization")
	FLinearColor HighlightLineColor = FLinearColor(1.f, 0.6f, 0.2f);
};

namespace UE::ControlRigEditor
{
	using FConstraintVisualizationParameters = FControlRigEditor_ConstraintVisualizationParameters;
}
