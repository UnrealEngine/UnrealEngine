// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ControlRigPhysicsCVarBindings.h"
#include "Input/Reply.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

//======================================================================================================================
// Top-level debug widget for ControlRigPhysics. Lays out the CVar controls in a 3-column grid
// (Override | Name | Value) so the Apply checkboxes and value widgets align neatly across rows.
//======================================================================================================================
class SControlRigPhysicsDebugWidget : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SControlRigPhysicsDebugWidget) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	FReply OnResetAllClicked();

	// Binding lifetime matches the widget. Kept as members so OnChangedDelegate bindings stay alive.
	TSharedPtr<FCVarSimpleToggleBinding>           EnableStepSolverBinding;
	TSharedPtr<FCVarOverrideNumericBinding<float>> FixedTimeStepBinding;
	TSharedPtr<FCVarOverrideNumericBinding<int32>> MaxTimeStepsBinding;
	TSharedPtr<FCVarOverrideNumericBinding<float>> MaxDeltaTimeBinding;
	TSharedPtr<FCVarSimpleToggleBinding>           AllowVisualizationBinding;
	TSharedPtr<FCVarOverrideToggleBinding>         ShowBodiesBinding;
	TSharedPtr<FCVarOverrideToggleBinding>         ShowCentreOfMassBinding;
	TSharedPtr<FCVarOverrideToggleBinding>         ShowJointsBinding;
	TSharedPtr<FCVarOverrideToggleBinding>         ShowControlsBinding;
	TSharedPtr<FCVarOverrideToggleBinding>         ShowActiveContactsBinding;
	TSharedPtr<FCVarOverrideToggleBinding>         ShowInactiveContactsBinding;
	TSharedPtr<FCVarOverrideToggleBinding>         ShowWorldObjectsBinding;
	TSharedPtr<FCVarOverrideToggleBinding>         ShowWorldOverlapBoxBinding;
	TSharedPtr<FCVarSimpleToggleBinding>           ShowSimulationSpaceInfoBinding;
};
