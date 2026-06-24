// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestErrorCapture.h"

#if WITH_MODULAR_TEST_RUNNER

std::atomic<FErrorLogCapture*> FErrorLogCapture::GActive{nullptr};

void FErrorLogCapture::RegisterActive(FErrorLogCapture* Capture)
{
	GActive.store(Capture, std::memory_order_relaxed);
}

void FErrorLogCapture::UnregisterActive(FErrorLogCapture* Capture)
{
	FErrorLogCapture* Expected = Capture;
	GActive.compare_exchange_strong(Expected, nullptr, std::memory_order_relaxed);
}

void FErrorLogCapture::SuspendActive()
{
	FErrorLogCapture* Active = GActive.load(std::memory_order_relaxed);
	if (Active != nullptr)
	{
		Active->SuspendCapture();
	}
}

void FErrorLogCapture::ResumeActive()
{
	FErrorLogCapture* Active = GActive.load(std::memory_order_relaxed);
	if (Active != nullptr)
	{
		Active->ResumeCapture();
	}
}

#endif // WITH_MODULAR_TEST_RUNNER
