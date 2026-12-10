// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
// HEADER_UNIT_SKIP - Deprecated
#include "Misc/CoreMiscDefines.h"
UE_DEPRECATED_HEADER(5.9, "MassEntityConcepts.h is deprecated. The element concepts have moved to MassCore's MassCoreConcepts.h. "
	"Do NOT use UE::Mass::CSubsystem - use UE::Mass::CSystem from MassCore's MassSystem.h instead, and declare FMassSystem "
	"wrappers for your subsystems with UE_DECLARE_MASS_SUBSYSTEM_WRAPPER + UE_DEFINE_MASS_SUBSYSTEM_WRAPPER.")
#include "Concepts/DerivedFrom.h"
#include "MassCoreConcepts.h"
#include "Subsystems/Subsystem.h"

namespace UE::Mass
{
	/**
	 * Deprecated (5.9): use UE::Mass::CSystem (MassCore's MassSystem.h) instead. Note that unlike CSubsystem,
	 * CSystem requires subsystem types to have a FMassSystem wrapper declared (UE_DECLARE_MASS_SUBSYSTEM_WRAPPER).
	 * The language doesn't allow deprecation attributes on concepts, so the warning comes from including this header.
	 */
	template<typename T>
	concept CSubsystem = UE::CDerivedFrom<Clean<T>, USubsystem>;
} // namespace UE::Mass
