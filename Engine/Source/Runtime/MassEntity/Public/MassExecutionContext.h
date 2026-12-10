// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
// HEADER_UNIT_SKIP - Deprecated
#include "Misc/CoreMiscDefines.h"
UE_DEPRECATED_HEADER(5.9, "MassExecutionContext.h has moved to the MassCore module and been renamed to Mass/ExecutionContext.h. "
	"Include Mass/ExecutionContext.h from MassCore and add a MassCore dependency to your .Build.cs. Code using the "
	"Engine-side FMassSubsystemAccess type should include MassEntity's MassSubsystemAccess.h directly.")
#include "Mass/ExecutionContext.h"
#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_9
// Downstream code used to get the world-bound FMassSubsystemAccess type via this header.
#include "MassSubsystemAccess.h"
#endif // UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_9
