// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassCoreConcepts.h"
#include "Subsystems/Subsystem.h"


// The element-related concepts (CFragment, CTag, CElement, ...), TElementType and MASS_STATIC_CHECK_FRAGMENT
// now live in MassCore's "MassCoreConcepts.h", included above. Only the USubsystem-based concept remains
// here since USubsystem lives in the Engine module, which MassCore doesn't depend on.
namespace UE::Mass
{
	template<typename T>
	concept CSubsystem = TIsDerivedFrom<Clean<T>, USubsystem>::Value;
} // namespace UE::Mass
