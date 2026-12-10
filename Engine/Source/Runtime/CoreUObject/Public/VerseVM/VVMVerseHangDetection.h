// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"

#ifndef UE_TRACK_ENSURE_OVERHEAD_DURING_SCRIPTS
#define UE_TRACK_ENSURE_OVERHEAD_DURING_SCRIPTS (DO_CHECK || DO_GUARD_SLOW || DO_ENSURE)
#endif

namespace VerseHangDetection
{

COREUOBJECT_API float VerseHangThreshold();
COREUOBJECT_API void SwapVerseHangThreshold(float& InOutHangThreshold);
COREUOBJECT_API bool ShouldExcludeOverhead();
COREUOBJECT_API bool ShouldDetectDuringDebugging();
COREUOBJECT_API bool IsComputationLimitExceeded(double StartTime, double HangThreshold = VerseHangThreshold(),
	bool bDetectDuringDebugging = ShouldDetectDuringDebugging());

struct FHangDetectionSettings
{
	float ThresholdSeconds = 0.0f;
	bool bDetectDuringDebugging = false;
};

/** Copies this thread's override so a watchdog thread can monitor the same execution policy. */
COREUOBJECT_API TOptional<FHangDetectionSettings> GetThreadOverride();

/**
 * Sets this thread's override until replaced or cleared.
 * Pass an unset optional to use global settings.
 * Call before entering Verse execution, because the watchdog captures the settings on entry.
 */
COREUOBJECT_API void SetThreadOverride(TOptional<FHangDetectionSettings> Override);

/**
 * Installs callbacks to be invoked when entering and exiting overhead scopes.
 *
 * @param OnOverheadBegin Callback invoked when entering an overhead scope.
 * @param OnOverheadEnd Callback invoked when exiting an overhead scope (with the time duration spent within it).
 */
COREUOBJECT_API void InstallOverheadTracking(TFunction<void()> OnOverheadBegin, TFunction<void(double Duration)> OnOverheadEnd);

/**
 * Clears installed callbacks that were being used for tracking overhead scopes.
 */
COREUOBJECT_API void UninstallOverheadTracking();

/**
 * Marks the beginning of an overhead scope.
 */
COREUOBJECT_API void BeginOverheadScope();

/**
 * Marks the end of an overhead scope.
 */
COREUOBJECT_API void EndOverheadScope();

} // namespace VerseHangDetection
