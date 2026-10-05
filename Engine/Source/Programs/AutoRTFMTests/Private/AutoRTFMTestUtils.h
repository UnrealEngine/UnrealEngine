// Copyright Epic Games, Inc. All Rights Reserved.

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
#include <string>
#include <vector>

namespace AutoRTFMTestUtils
{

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
