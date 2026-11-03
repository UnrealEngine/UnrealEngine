// Copyright Epic Games, Inc. All Rights Reserved.
// w161: the Clang math without x86 intrinsics. (UE59: PLATFORM_ENABLE_VECTORINTRINSICS is not 0 on Wasm: it follows
// WASM_SSE_EMULATION, 1 by default, so UE's vector math uses SSE through Emscripten's headers; FPlatformMath stays Clang's.)

#pragma once

#include "CoreTypes.h"
#include "Clang/ClangPlatformMath.h"
#include "WasmSystemIncludes.h"

struct FWasmPlatformMath : public FClangPlatformMath
{
};

typedef FWasmPlatformMath FPlatformMath;
