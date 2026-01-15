// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM/Testing.h"

#if AUTORTFM_ENABLE_TEST_UTILS

namespace AutoRTFM::Testing
{

// Installs a crash handler to print the callstack if the process crashes.
// Can only be called once for the process.
AUTORTFM_DISABLE CORE_API void PrintCallstackOnCrash();

}

#endif // AUTORTFM_ENABLE_TEST_UTILS
