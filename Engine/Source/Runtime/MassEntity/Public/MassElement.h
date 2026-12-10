// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
// HEADER_UNIT_SKIP - Deprecated
#include "Misc/CoreMiscDefines.h"
UE_DEPRECATED_HEADER(5.9, "MassElement.h has moved to the MassCore module and been renamed to Mass/Element.h. "
	"Include Mass/Element.h from MassCore and add a MassCore dependency to your .Build.cs.")

#include "MassSystem.h"
#include "Mass/Element.h"

using FMassExternalSubsystemBitSet UE_DEPRECATED(5.8, "Use FMassSystemBitSet instead. "
	"Static methods like GetTypeIndex<USubsystem>() no longer work - "
	"use FMassSystemBitSet::GetTypeIndex<FMassSystem_XxxSubsystem>().") = FMassSystemBitSet;
