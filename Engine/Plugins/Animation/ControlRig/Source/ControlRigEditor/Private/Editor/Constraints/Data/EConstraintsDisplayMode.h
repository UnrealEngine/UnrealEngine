// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EConstraintsDisplayMode.generated.h"

UENUM()
enum class EControlRigEditor_ConstraintsDisplayMode : uint8
{
	/** Only show UI for creating new constrains */
	CreateConstrains,
	/** Only show UI for viewing constraints */
	ViewConstraints,
	
	/** Show all UI */
	All,
	
	Count
};

namespace UE::ControlRigEditor
{
using EConstraintsDisplayMode = EControlRigEditor_ConstraintsDisplayMode;
}