// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_MODULAR_TEST_RUNNER

#include "ModularTest.h"
#include "Logging/LogVerbosity.h"
#include <atomic>

/**
 * Output device that captures error-level log messages and routes them
 * to the currently-executing UModularTest. Thread-safe via atomics.
 *
 * Usage: create one instance, add to GLog, swap the test pointer via
 * SetCurrentTest() between tests. The same instance is shared across
 * all tests in a run.
 */
class FErrorLogCapture : public FOutputDevice
{
public:
	MODULARTESTFRAMEWORK_API FErrorLogCapture();
	MODULARTESTFRAMEWORK_API virtual ~FErrorLogCapture();

	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if (Verbosity != ELogVerbosity::Error)
		{
			return;
		}

		if (SuspendCount.load(std::memory_order_relaxed) > 0)
		{
			return;
		}

		UModularTest* Test = CurrentTest.load(std::memory_order_relaxed);
		if (!Test)
		{
			return;
		}

		// Tolerant tests (E2E) drop only the project's benign bring-up categories; everything else still fails.
		if (!bFailOnIgnoreListedErrors.load(std::memory_order_relaxed) && IgnoredCategories.Contains(Category))
		{
			return;
		}

		int32 Count = CapturedCount.fetch_add(1, std::memory_order_relaxed);
		if (Count < MaxCapturedErrors)
		{
			Test->AddError(FString::Printf(TEXT("[%ls] %ls"), *Category.ToString(), V));
		}
		else if (Count == MaxCapturedErrors)
		{
			Test->AddError(TEXT("(additional error-level log entries suppressed)"));
		}
	}

	virtual bool CanBeUsedOnMultipleThreads() const override
	{
		return true;
	}

	void SetCurrentTest(UModularTest* Test)
	{
		CurrentTest.store(Test, std::memory_order_relaxed);
		CapturedCount.store(0, std::memory_order_relaxed);
		bFailOnIgnoreListedErrors.store(Test ? Test->ShouldFailOnIgnoreListedErrors() : true, std::memory_order_relaxed);
	}

	void SuspendCapture()
	{
		SuspendCount.fetch_add(1, std::memory_order_relaxed);
	}

	void ResumeCapture()
	{
		SuspendCount.fetch_sub(1, std::memory_order_relaxed);
	}

	// A test that tolerates ignore-listed errors must still fail on ensures; no-ops for strict tests so Serialize stays the sole sink.
	void HandleEnsureFailed(const ANSICHAR* Expr, const ANSICHAR* File, int32 Line, const TCHAR* Msg, const TCHAR* CombinedErrorMsg)
	{
		if (SuspendCount.load(std::memory_order_relaxed) > 0)
		{
			return;
		}

		if (bFailOnIgnoreListedErrors.load(std::memory_order_relaxed))
		{
			return;
		}

		UModularTest* Test = CurrentTest.load(std::memory_order_relaxed);
		if (!Test)
		{
			return;
		}

		Test->AddError(FString::Printf(TEXT("Ensure failed: %hs [%hs:%d] %s"), Expr, File, Line, Msg ? Msg : TEXT("")));
	}

	static MODULARTESTFRAMEWORK_API void RegisterActive(FErrorLogCapture* Capture);
	static MODULARTESTFRAMEWORK_API void UnregisterActive(FErrorLogCapture* Capture);
	static MODULARTESTFRAMEWORK_API void SuspendActive();
	static MODULARTESTFRAMEWORK_API void ResumeActive();

private:
	static constexpr int32 MaxCapturedErrors = 10;
	std::atomic<UModularTest*> CurrentTest{nullptr};
	std::atomic<int32> CapturedCount{0};
	std::atomic<int32> SuspendCount{0};
	std::atomic<bool> bFailOnIgnoreListedErrors{true};
	FDelegateHandle EnsureFailedHandle;

	// Built once in the constructor from project config; immutable after, so Serialize reads it lock-free.
	TSet<FName> IgnoredCategories;

	// Out-of-line definition (in ModularTestErrorCapture.cpp) so framework + runner DLLs share one slot;
	// inline static would give each DLL its own copy and the suspend/register sites would never meet.
	static MODULARTESTFRAMEWORK_API std::atomic<FErrorLogCapture*> GActive;
};

#endif // WITH_MODULAR_TEST_RUNNER
