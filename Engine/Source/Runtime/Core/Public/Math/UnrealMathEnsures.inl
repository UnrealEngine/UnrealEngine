// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// This code was moved from LogMacros.h in 6.0.
// It should be moved into UnrealMathUtility.h when the deprecated include in LogMacros.h has been removed.
// IWYU pragma: private, include "Math/UnrealMathUtility.h"

#ifndef UE_PRIVATE_ALLOW_DEFINE_MATH_ENSURES
#error This file must be included through Math/UnrealMathUtility.h
#endif

#ifndef UE_PRIVATE_DEFINED_MATH_ENSURES
#define UE_PRIVATE_DEFINED_MATH_ENSURES

extern CORE_API int32 GEnsureOnNANDiagnostic;

// Macro to either log an error or ensure on a NaN error.
#if DO_CHECK && !USING_CODE_ANALYSIS
namespace UEAsserts_Private
{
	CORE_API void VARARGS InternalLogNANDiagnosticMessage(const TCHAR* FormattedMsg, ...); // UE_LOG(LogCore, Error, _FormatString_, ##__VA_ARGS__);
}
#define logOrEnsureNanError(_FormatString_, ...) \
	if (!GEnsureOnNANDiagnostic)\
	{\
		static bool OnceOnly = false;\
		if (!OnceOnly)\
		{\
			UEAsserts_Private::InternalLogNANDiagnosticMessage(_FormatString_, ##__VA_ARGS__); \
			OnceOnly = true;\
		}\
	}\
	else\
	{\
		ensureMsgf(!GEnsureOnNANDiagnostic, _FormatString_, ##__VA_ARGS__); \
	}
#else
#define logOrEnsureNanError(_FormatString_, ...)
#endif // DO_CHECK

#endif // UE_PRIVATE_DEFINED_MATH_ENSURES
