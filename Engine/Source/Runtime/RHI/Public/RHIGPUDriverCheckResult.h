// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Internationalization/Text.h"

/**
 * The result of the GPU graphics driver check.
 * On Windows and Linux this reflects the driver denylist.
 * On Mac the GPU driver ships inside the operating system, so it reflects whether macOS is up to date.
 */
enum class ERHIGPUDriverCheckResult : uint8
{
	/** The driver could not be evaluated, for example the adapter or driver details were not readable */
	Unknown,
	/** The GPU is a case the check does not cover, such as a pre-GCN AMD card */
	NotApplicable,
	/** The driver was checked and has no known issues */
	NoKnownIssues,
	/** The driver was checked and has known issues */
	KnownIssues,
};

struct FRHIGPUDriverCheckResult
{
	/** The overall result of the check */
	ERHIGPUDriverCheckResult Result = ERHIGPUDriverCheckResult::Unknown;

	/** True when the latest available driver is denylisted, so a specific version is recommended rather than the latest one */
	bool bLatestDriverIsDenylisted = false;

	/** Whether a newer driver can be installed on this GPU, set only when Result is KnownIssues */
	bool bDriverIsUpdatable = false;

	/** The adapter generation used for the check, after any config override */
	uint32 AdapterGeneration = 0;

	/** The driver version the denylist recommends upgrading to. Empty when none is recommended */
	FString SuggestedDriverVersion;

	/** The rendering API the denylist entry is limited to, so switching API is an alternative to updating. Empty when it applies to all APIs */
	FString RHINameConstraint;

	/** The reason the driver is denylisted, taken from the denylist entry. Empty when not denylisted */
	FString DenylistReason;

	/** The vendor's driver download page for this GPU. Set for any known vendor on Windows and Linux. Always empty on Mac, where the driver ships inside the OS */
	FText DriverDownloadUrl;
};

/** Evaluate the current GPU driver and return the result without showing any UI or changing engine state */
extern RHI_API FRHIGPUDriverCheckResult RHIDetectBadDrivers();
