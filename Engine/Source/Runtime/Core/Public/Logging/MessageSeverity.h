// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"
#include "Misc/EnumRange.h"

/** The severity of the message type */
namespace EMessageSeverity
{
	/** Ordered according to their severity */
	enum Type : int
	{
		CriticalError UE_DEPRECATED(5.1, "CriticalError was removed because it can't trigger an assert at the callsite. Use 'checkf' instead.") = 0,
		Error = 1,
		PerformanceWarning = 2,
		Warning = 3,
		Info = 4,	// Should be last
	};
}
ENUM_RANGE_BY_FIRST_AND_LAST(EMessageSeverity::Type, EMessageSeverity::Error, EMessageSeverity::Info);
