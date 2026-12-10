// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Clang/ClangPlatformCodeAnalysis.h"

#define INSTRUMENTATION_FUNCTION_BASE_ATTRIBUTES __declspec(safebuffers) __attribute__((disable_sanitizer_instrumentation))

#if UE_AUTORTFM
	#include "AutoRTFM/Constants.h"
	// autortfm_mode_internal are prevented from being inlined, so we only use that attribute on entry points
	#define INSTRUMENTATION_ENTRYPOINT_ATTRIBUTES INSTRUMENTATION_FUNCTION_BASE_ATTRIBUTES __attribute__((autortfm(autortfm_mode_internal)))
	// use autortfm disable once we're inside race detection code to allow inlining
	#define INSTRUMENTATION_FUNCTION_ATTRIBUTES   INSTRUMENTATION_FUNCTION_BASE_ATTRIBUTES __attribute__((autortfm(autortfm_mode_disable)))
#else
	#define INSTRUMENTATION_FUNCTION_ATTRIBUTES   INSTRUMENTATION_FUNCTION_BASE_ATTRIBUTES
	#define INSTRUMENTATION_ENTRYPOINT_ATTRIBUTES INSTRUMENTATION_FUNCTION_BASE_ATTRIBUTES
#endif
