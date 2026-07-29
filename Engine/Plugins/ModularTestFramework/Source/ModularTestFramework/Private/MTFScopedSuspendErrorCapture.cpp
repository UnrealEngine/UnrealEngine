// Copyright Epic Games, Inc. All Rights Reserved.

#include "MTFScopedSuspendErrorCapture.h"

#if WITH_MODULAR_TEST_RUNNER

#include "ModularTestErrorCapture.h"

FMTFScopedSuspendErrorCapture::FMTFScopedSuspendErrorCapture(EMTFSuppressionOwner InOwner)
	: Owner(InOwner)
{
	FErrorLogCapture::SuspendActive(Owner);
}

FMTFScopedSuspendErrorCapture::~FMTFScopedSuspendErrorCapture()
{
	FErrorLogCapture::ResumeActive(Owner);
}

#endif // WITH_MODULAR_TEST_RUNNER
