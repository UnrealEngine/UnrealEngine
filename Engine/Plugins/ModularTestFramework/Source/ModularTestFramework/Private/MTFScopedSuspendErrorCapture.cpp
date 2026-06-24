// Copyright Epic Games, Inc. All Rights Reserved.

#include "MTFScopedSuspendErrorCapture.h"

#if WITH_MODULAR_TEST_RUNNER

#include "ModularTestErrorCapture.h"

FMTFScopedSuspendErrorCapture::FMTFScopedSuspendErrorCapture()
{
	FErrorLogCapture::SuspendActive();
}

FMTFScopedSuspendErrorCapture::~FMTFScopedSuspendErrorCapture()
{
	FErrorLogCapture::ResumeActive();
}

#endif // WITH_MODULAR_TEST_RUNNER
