// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EConstraintSelectionAutoMode.generated.h"

/**
 * Controls whether selecting a control in the viewport automatically fills one of the constraint's targets.
 */
UENUM()
enum class EControlRigEditor_ConstraintSelectionAutoMode : uint8
{
	/** No auto-fill: pick child and parent manually. */
	None,

	/** Each new selection sets the children only. */
	AutoChild,

	/** Each new selection sets the parent only. */
	AutoParent,

	/** Each new selection becomes the new parent, and the previous parent becomes the new child. */
	Cycle,

	Count UMETA(Hidden)
};

namespace UE::ControlRigEditor
{
using EConstraintSelectionAutoMode = EControlRigEditor_ConstraintSelectionAutoMode;
}