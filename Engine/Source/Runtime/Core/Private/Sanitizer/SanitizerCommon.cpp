// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Sanitizer/SanitizerCommon.h"

#include "Misc/CoreMiscDefines.h"

#if USING_INSTRUMENTATION

DEFINE_LOG_CATEGORY(LogSanitizerCommon);

namespace UE::Sanitizer::CommonBase
{
	volatile bool bIsResettingShadow = false;
	volatile uint32 ResettingShadowThreadId = 0;
}

#endif // USING_INSTRUMENTATION
