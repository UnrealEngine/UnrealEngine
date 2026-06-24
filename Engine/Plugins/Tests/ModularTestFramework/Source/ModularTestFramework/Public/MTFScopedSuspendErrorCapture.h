// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_MODULAR_TEST_RUNNER

class FMTFScopedSuspendErrorCapture
{
public:
	MODULARTESTFRAMEWORK_API FMTFScopedSuspendErrorCapture();
	MODULARTESTFRAMEWORK_API ~FMTFScopedSuspendErrorCapture();

	FMTFScopedSuspendErrorCapture(const FMTFScopedSuspendErrorCapture&) = delete;
	FMTFScopedSuspendErrorCapture& operator=(const FMTFScopedSuspendErrorCapture&) = delete;
};

#else // !WITH_MODULAR_TEST_RUNNER

class FMTFScopedSuspendErrorCapture
{
public:
	FMTFScopedSuspendErrorCapture() = default;
	~FMTFScopedSuspendErrorCapture() = default;
};

#endif // WITH_MODULAR_TEST_RUNNER
