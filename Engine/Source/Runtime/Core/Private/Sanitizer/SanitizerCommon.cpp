// Copyright Epic Games, Inc. All Rights Reserved.

#include "Sanitizer/SanitizerCommon.h"

#include "Misc/CoreMiscDefines.h"

#if USING_INSTRUMENTATION

DEFINE_LOG_CATEGORY(LogSanitizerCommon);

namespace UE::Sanitizer::CommonBase
{
	volatile bool bIsResettingShadow = false;
	thread_local bool bIsResettingShadowThread = false;
}

#endif // USING_INSTRUMENTATION
