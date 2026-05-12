// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ControlRigDynamicsCVarBindings.h"
#include "Input/Reply.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

//======================================================================================================================
// Top-level debug widget for ControlRigDynamics. Lays out the CVar controls in a 3-column grid
// (Override | Name | Value) so the Apply checkboxes and value widgets align neatly across rows.
//======================================================================================================================
class SControlRigDynamicsDebugWidget : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SControlRigDynamicsDebugWidget) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	FReply OnResetAllClicked();

	// Binding lifetime matches the widget. Kept as members so OnChangedDelegate bindings stay alive.
	TSharedPtr<FCVarSimpleToggleBinding> EnableStepSolverBinding;
	TSharedPtr<FCVarOverrideNumericBinding<float>> MaxTimeStepBinding;
	TSharedPtr<FCVarOverrideNumericBinding<int32>> MaxNumStepsBinding;
	TSharedPtr<FCVarSimpleToggleBinding>   AllowVisualizationBinding;
	TSharedPtr<FCVarOverrideToggleBinding> ShowParticlesBinding;
	TSharedPtr<FCVarOverrideToggleBinding> ShowCollidersBinding;
	TSharedPtr<FCVarOverrideToggleBinding> ShowConfinersBinding;
	TSharedPtr<FCVarOverrideToggleBinding> ShowSkeletalConstraintsBinding;
	TSharedPtr<FCVarOverrideToggleBinding> ShowHardConstraintsBinding;
	TSharedPtr<FCVarOverrideToggleBinding> ShowSoftConstraintsBinding;
	TSharedPtr<FCVarOverrideToggleBinding> ShowAngleLimitsBinding;
	TSharedPtr<FCVarOverrideToggleBinding> ShowConeLimitsBinding;
	TSharedPtr<FCVarEnumDropdownBinding>   ParticleValueDisplayBinding;
};
