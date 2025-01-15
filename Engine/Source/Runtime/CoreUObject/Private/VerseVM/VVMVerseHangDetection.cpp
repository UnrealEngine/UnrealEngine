// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseVM/VVMVerseHangDetection.h"
#include "AutoRTFM/AutoRTFM.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "VerseVM/VVMLog.h"

static float GVerseHangDetectionThresholdSeconds = 3.0f;
static float GVerseHangDetectionThresholdSecondsDuringCook = 120.0f;
static float GVerseHangDetectionThresholdSecondsWithAutoRTFMMemoryValidationEnabled = 120.0f;
static bool GVerseHangDetectionDuringDebugging = false;

static void OnVerseHangDetectionThresholdChanged()
{
	UE_LOG(LogVerseVM, Log, TEXT("Verse hang detection threshold changed to '%f'"), GVerseHangDetectionThresholdSeconds);
}

static FAutoConsoleVariableRef CVarVerseHangDetectionThreshold(
	TEXT("verse.HangDetectionThresholdSeconds"),
	GVerseHangDetectionThresholdSeconds,
	TEXT("Maximum time a Verse script is permitted to run before a runtime error is triggered.\n"),
	FConsoleVariableDelegate::CreateStatic([](IConsoleVariable*) { OnVerseHangDetectionThresholdChanged(); }),
	ECVF_Default);

static FAutoConsoleVariableRef CVarVerseHangDetectionThresholdDuringCook(
	TEXT("verse.HangDetectionThresholdSecondsDuringCook"),
	GVerseHangDetectionThresholdSecondsDuringCook,
	TEXT("Maximum time a Verse script is permitted to run before a runtime error is triggered - in the cooker.\n"),
	ECVF_Default);

static FAutoConsoleVariableRef CVarVerseHangDetectionDuringDebugging(
	TEXT("verse.HangDetectionDuringDebugging"),
	GVerseHangDetectionDuringDebugging,
	TEXT("True if verse hang detection should be enabled during debugging.\n"),
	ECVF_Default);

namespace VerseHangDetection
{

float VerseHangThreshold()
{
#if !UE_BUILD_SHIPPING
	if (::IsRunningCommandlet())
	{
		return GVerseHangDetectionThresholdSecondsDuringCook;
	}
	if (AutoRTFM::ForTheRuntime::GetMemoryValidationLevel() != AutoRTFM::EMemoryValidationLevel::Disabled)
	{
		return GVerseHangDetectionThresholdSecondsWithAutoRTFMMemoryValidationEnabled;
	}
#endif // UE_BUILD_SHIPPING
	return GVerseHangDetectionThresholdSeconds;
}

bool IsComputationLimitExceeded(const double StartTime)
{
	if (StartTime == 0.0f)
	{
		return false;
	}

	double RunningTime = ::FPlatformTime::Seconds() - StartTime;
	if (RunningTime < VerseHangThreshold() || (!GVerseHangDetectionDuringDebugging && ::FPlatformMisc::IsDebuggerPresent()))
	{
		return false;
	}
	return true;
}

} // namespace VerseHangDetection
