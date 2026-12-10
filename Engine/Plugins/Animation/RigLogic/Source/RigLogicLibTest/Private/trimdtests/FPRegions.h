// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Included ahead of a TU's first TRiMD header: the TU's own opt-in to the floating-point model regions, which
// TRIMD_TEST_FP_REGIONS_OFF on the suite's command line withholds, for a build that hands the suite a strict model
// instead.
#if !defined(TRIMD_TEST_FP_REGIONS_OFF) && !defined(TRIMD_ENABLE_FP_REGIONS)
    #define TRIMD_ENABLE_FP_REGIONS
#endif
