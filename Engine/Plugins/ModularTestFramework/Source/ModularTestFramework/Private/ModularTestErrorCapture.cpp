// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestErrorCapture.h"

#if WITH_MODULAR_TEST_RUNNER

#include "Misc/CoreDelegates.h"
#include "Misc/ConfigCacheIni.h"

std::atomic<FErrorLogCapture*> FErrorLogCapture::GActive{nullptr};

FErrorLogCapture::FErrorLogCapture()
{
	TArray<FString> Configured;
	GConfig->GetArray(TEXT("/Script/Engine.AutomationTestSettings"), TEXT("ErrorLogCategoriesToIgnore"), Configured, GEngineIni);
	for (const FString& Category : Configured)
	{
		IgnoredCategories.Add(FName(*Category));
	}

	// The ensure floor is the sole sink for ensures: drop the ensure's own LogOutputDevice line so it is not double-counted.
	// Owned here, not the project ignore-list, so editing that list cannot break the de-dup.
	IgnoredCategories.Add(FName(TEXT("LogOutputDevice")));

	EnsureFailedHandle = FCoreDelegates::OnEnsureFailed.AddRaw(this, &FErrorLogCapture::HandleEnsureFailed);
}

FErrorLogCapture::~FErrorLogCapture()
{
	FCoreDelegates::OnEnsureFailed.Remove(EnsureFailedHandle);
	UnregisterActive(this);
	GLog->RemoveOutputDevice(this);
}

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
