// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestErrorCapture.h"

#if WITH_MODULAR_TEST_RUNNER

#include "Misc/CoreDelegates.h"
#include "Misc/ConfigCacheIni.h"

std::atomic<FErrorLogCapture*> FErrorLogCapture::GActive{nullptr};

bool& FErrorLogCapture::InsideCaptureFlag()
{
	static thread_local bool bInsideCapture = false;

	return bInsideCapture;
}

FErrorLogCapture::FErrorLogCapture()
	: LogOutputDeviceCategory(TEXT("LogOutputDevice"))
{
	TArray<FString> ConfiguredErrorCategories;
	GConfig->GetArray(TEXT("/Script/Engine.AutomationTestSettings"), TEXT("ErrorLogCategoriesToIgnore"), ConfiguredErrorCategories, GEngineIni);
	for (const FString& Category : ConfiguredErrorCategories)
	{
		IgnoredCategories.Add(FName(*Category));
	}

	GConfig->GetBool(TEXT("/Script/Engine.AutomationTestSettings"), TEXT("bCaptureWarningLogs"), bCaptureWarningLogs, GEngineIni);

	FString BehaviorText;
	GConfig->GetString(TEXT("/Script/Engine.AutomationTestSettings"), TEXT("SuppressedLogEventBehavior"), BehaviorText, GEngineIni);

	if (BehaviorText.Equals(TEXT("Warn"), ESearchCase::IgnoreCase))
	{
		SuppressedBehavior = EMTFSuppressedRecordBehavior::Warn;
	}
	else if (BehaviorText.Equals(TEXT("Error"), ESearchCase::IgnoreCase))
	{
		SuppressedBehavior = EMTFSuppressedRecordBehavior::Error;
	}

	TArray<FString> ConfiguredWarningCategories;
	GConfig->GetArray(TEXT("/Script/Engine.AutomationTestSettings"), TEXT("WarningLogCategoriesToIgnore"), ConfiguredWarningCategories, GEngineIni);
	for (const FString& Category : ConfiguredWarningCategories)
	{
		WarningIgnoredCategories.Add(FName(*Category));
	}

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

void FErrorLogCapture::SuspendActive(EMTFSuppressionOwner Owner)
{
	FErrorLogCapture* Active = GActive.load(std::memory_order_relaxed);
	if (Active != nullptr)
	{
		Active->SuspendCapture(Owner);
	}
}

void FErrorLogCapture::ResumeActive(EMTFSuppressionOwner Owner)
{
	FErrorLogCapture* Active = GActive.load(std::memory_order_relaxed);
	if (Active != nullptr)
	{
		Active->ResumeCapture(Owner);
	}
}

#endif // WITH_MODULAR_TEST_RUNNER
