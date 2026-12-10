// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
// HEADER_UNIT_SKIP - Deprecated
#include "Misc/CoreMiscDefines.h"
UE_DEPRECATED_HEADER(5.9, "MassEntityUtils.h has moved to the MassCore module and been renamed to Mass/EntityUtils.h. "
	"Include Mass/EntityUtils.h from MassCore and add a MassCore dependency to your .Build.cs. The world-bound helpers "
	"(GetEntityManager/GetEntityManagerChecked and the UWorld-based execution-flags functions) now live in MassEntity's "
	"MassWorldUtils.h.")
#include "Mass/EntityUtils.h"
#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_9
// Included for source compatibility with code that got the world-bound utility functions
// (which live in MassWorldUtils.h) via this header.
#include "MassWorldUtils.h"
#endif // UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_9
