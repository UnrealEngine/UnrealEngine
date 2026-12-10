// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM.h"
#include "AutoRTFM/Defines.h"
#include "AutoRTFM/Testing.h"
#include "Containers/StringConv.h"
#include "HAL/Platform.h"
#include "Logging/StructuredLog.h"
#include "Misc/FeedbackContext.h"
#include "Tests/CaptureWarningContext.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <vector>

namespace AutoRTFMTestUtils
{

// A manually reset event, built on a condition variable, that one thread can
// use to wake other threads. Every member function runs in the open, so the
// event can be signalled and waited upon from within a transaction without
// the transaction tracking its internal state.
class AUTORTFM_OPEN FEvent final
{
public:
	// Sets the event and wakes every thread blocked in Wait(). Once set, the
	// event stays set, so later calls to Wait() return immediately.
	void Signal()
	{
		{
			std::lock_guard Lock(Mutex);
			bSignalled = true;
		}
		CV.notify_all();
	}

	// Blocks until the event has been signalled.
	void Wait()
	{
		std::unique_lock Lock(Mutex);
		CV.wait(Lock, [this] { return bSignalled; });
	}

	// Blocks until the event has been signalled or Timeout has elapsed.
	// Returns true if the event was signalled, or false if the wait timed out.
	bool Wait(std::chrono::milliseconds Timeout)
	{
		std::unique_lock Lock(Mutex);
		return CV.wait_for(Lock, Timeout, [this] { return bSignalled; });
	}

private:
	std::mutex Mutex;
	std::condition_variable CV;
	bool bSignalled = false;
};

// Temporarily changes the AutoRTFM retry mode for the lifetime of the FScopedRetry object.
struct FScopedRetry
{
	FScopedRetry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState NewRetry)
		: OldRetry(AutoRTFM::ForTheRuntime::GetRetryTransaction())
	{
		AutoRTFM::ForTheRuntime::SetRetryTransaction(NewRetry);
	}

	~FScopedRetry()
	{
		AutoRTFM::ForTheRuntime::SetRetryTransaction(OldRetry);
	}

	AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState OldRetry;
};

#if AUTORTFM_SANITIZER && AUTORTFM_ENABLE_TEST_UTILS
using FCaptureCallstack = size_t (*)(size_t, autortfm_callstack_frame*);

// Overrides capture only on the calling thread; the installed callback itself stays unchanged.
class FScopedCaptureCallstack final
{
public:
	AUTORTFM_DISABLE explicit FScopedCaptureCallstack(FCaptureCallstack Capture);
	AUTORTFM_DISABLE ~FScopedCaptureCallstack();

	FScopedCaptureCallstack(const FScopedCaptureCallstack&) = delete;
	FScopedCaptureCallstack& operator=(const FScopedCaptureCallstack&) = delete;

private:
	FCaptureCallstack Previous;
};

// Called only during the pre-initialization InterceptExternAPIs hook.
AUTORTFM_DISABLE void InstallCaptureCallstackOverride(autortfm_extern_api& API);
#endif

#if AUTORTFM_SANITIZER
// A helper class that temporarily changes the AutoRTFM sanitizer mode for the
// lifetime of the object, restoring the original level on destruction.
class FScopedSanitizerMode
{
public:
	FScopedSanitizerMode(AutoRTFM::Sanitizer::EMode NewMode)
		: PrevMode(AutoRTFM::Sanitizer::GetMode())
	{
		AutoRTFM::Sanitizer::SetMode(NewMode);
	}

	~FScopedSanitizerMode()
	{
		AutoRTFM::Sanitizer::SetMode(PrevMode);
	}
private:
	FScopedSanitizerMode(const FScopedSanitizerMode&) = delete;
	FScopedSanitizerMode& operator = (const FScopedSanitizerMode&) = delete;

	const AutoRTFM::Sanitizer::EMode PrevMode;
};
#endif // AUTORTFM_SANITIZER

#define AUTORTFM_SCOPED_DISABLE_RETRY() \
	AutoRTFMTestUtils::FScopedRetry ScopedDisableRetry \
		{AutoRTFM::ForTheRuntime::NoRetry}

#if AUTORTFM_SANITIZER
#define AUTORTFM_SCOPED_SANITIZER_MODE_DISABLE() \
	AutoRTFMTestUtils::FScopedSanitizerMode ScopedSanitizerModeWarning \
		{AutoRTFM::Sanitizer::EMode::Disabled}
#define AUTORTFM_SCOPED_SANITIZER_MODE_WARN() \
	AutoRTFMTestUtils::FScopedSanitizerMode ScopedSanitizerModeWarning \
		{AutoRTFM::Sanitizer::EMode::Warn}
#else
#define AUTORTFM_SCOPED_SANITIZER_MODE_DISABLE() static_assert(true) /* require semicolon */
#endif

static constexpr TCHAR kMemoryModifiedInOpenWarning[] =
	TEXT("This may lead to memory corruption if the transaction is aborted.");

class FScopedEnsureOnInternalAbort final
{
public:
	FScopedEnsureOnInternalAbort(const bool bState)
		: bOriginal(AutoRTFM::ForTheRuntime::GetEnsureOnInternalAbort())
	{
		AutoRTFM::ForTheRuntime::SetEnsureOnInternalAbort(bState);
	}

	~FScopedEnsureOnInternalAbort()
	{
		AutoRTFM::ForTheRuntime::SetEnsureOnInternalAbort(bOriginal);
	}

private:
	FScopedEnsureOnInternalAbort(const FScopedEnsureOnInternalAbort&) = delete;
	FScopedEnsureOnInternalAbort& operator = (const FScopedEnsureOnInternalAbort&) = delete;

	const bool bOriginal;
};

class FScopedInternalAbortAction final
{
public:
	FScopedInternalAbortAction(AutoRTFM::ForTheRuntime::EAutoRTFMInternalAbortActionState State)
		: Original(AutoRTFM::ForTheRuntime::GetInternalAbortAction())
	{
		AutoRTFM::ForTheRuntime::SetInternalAbortAction(State);
	}

	~FScopedInternalAbortAction()
	{
		AutoRTFM::ForTheRuntime::SetInternalAbortAction(Original);
	}

private:
	FScopedInternalAbortAction(const FScopedInternalAbortAction&) = delete;
	FScopedInternalAbortAction& operator = (const FScopedInternalAbortAction&) = delete;

	const AutoRTFM::ForTheRuntime::EAutoRTFMInternalAbortActionState Original;
};

}
