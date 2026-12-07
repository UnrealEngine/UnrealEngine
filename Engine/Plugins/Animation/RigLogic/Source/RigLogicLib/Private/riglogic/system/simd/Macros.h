// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// TRiMD's scoped FP-model pragmas (TRIMD_PRECISE_FP_BEGIN/END, TRIMD_FAST_FP_BEGIN/END) for TUs that open the region
// BEFORE trimd is parsed. trimd/FPModel.h includes only trimd/Macros.h, so it cannot reach trimd/Platform.h ahead of SIMD.h.
#include <trimd/FPModel.h>
