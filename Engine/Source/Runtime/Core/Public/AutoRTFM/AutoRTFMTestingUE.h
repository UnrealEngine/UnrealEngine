// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM/Testing.h"


namespace AutoRTFM::Testing
{

#if AUTORTFM_ENABLE_TEST_UTILS
// Installs a crash handler to print the callstack if the process crashes.
// Can only be called once for the process.
AUTORTFM_DISABLE CORE_API void PrintCallstackOnCrash();
#else
inline void PrintCallstackOnCrash() {}
#endif

}

