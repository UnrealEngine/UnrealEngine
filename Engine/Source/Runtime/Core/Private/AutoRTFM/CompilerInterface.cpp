// Copyright Epic Games, Inc. All Rights Reserved.

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "AutoRTFM/AutoRTFM.h"
#include "ContextInlines.h"
#include "FunctionMapInlines.h"
#include "Memcpy.h"

namespace AutoRTFM
{

void AbortDueToBadAlignment(FContext* Context, void* Ptr, size_t Alignment, const char* Message = nullptr)
{
    Context->DumpState();
    fprintf(stderr, "Aborting because alignment error: expected alignment %zu, got pointer %p.\n", Alignment, Ptr);
    if (Message)
    {
        fprintf(stderr, "%s\n", Message);
    }
    abort();
}

void CheckAlignment(FContext* Context, void* Ptr, size_t AlignmentMask)
{
    if (reinterpret_cast<uintptr_t>(Ptr) & AlignmentMask)
    {
        AbortDueToBadAlignment(Context, Ptr, AlignmentMask + 1);
    }
}

#if !UE_BUILD_SHIPPING

// Check for writes to null in development code, so that the inevitable crash will occur
// in the caller's code rather than in the AutoRTFM runtime.
#define UE_AUTORTFM_HANDLE_NULL_WRITE(Ptr)  \
    do                                      \
    {                                       \
        if (UNLIKELY(Ptr == nullptr))       \
        {                                   \
            return;                         \
        }                                   \
    }                                       \
    while (0)

#else

// In shipping code, we don't want to spend any cycles on a redundant check.
// We do want the compiler to optimize as if the pointer is non-null, though.
#define UE_AUTORTFM_HANDLE_NULL_WRITE(Ptr)  \
    UE_ASSUME(Ptr != nullptr)

#endif

extern "C" UE_AUTORTFM_API AUTORTFM_NO_ASAN void autortfm_record_write(void* Ptr, size_t Size)
{
	UE_AUTORTFM_HANDLE_NULL_WRITE(Ptr);
	FContext* Context = FContext::Get();
	Context->RecordWrite(Ptr, Size);
}

extern "C" UE_AUTORTFM_API AUTORTFM_NO_ASAN void autortfm_record_write_1(void* Ptr)
{
	UE_AUTORTFM_HANDLE_NULL_WRITE(Ptr);
	FContext* Context = FContext::Get();
	Context->RecordWrite<1>(Ptr);
}

extern "C" UE_AUTORTFM_API AUTORTFM_NO_ASAN void autortfm_record_write_2(void* Ptr)
{
	UE_AUTORTFM_HANDLE_NULL_WRITE(Ptr);
	FContext* Context = FContext::Get();
	Context->RecordWrite<2>(Ptr);
}

extern "C" UE_AUTORTFM_API AUTORTFM_NO_ASAN void autortfm_record_write_4(void* Ptr)
{
	UE_AUTORTFM_HANDLE_NULL_WRITE(Ptr);
	FContext* Context = FContext::Get();
	Context->RecordWrite<4>(Ptr);
}

extern "C" UE_AUTORTFM_API AUTORTFM_NO_ASAN void autortfm_record_write_8(void* Ptr)
{
	UE_AUTORTFM_HANDLE_NULL_WRITE(Ptr);
	FContext* Context = FContext::Get();
	Context->RecordWrite<8>(Ptr);
}

extern "C" UE_AUTORTFM_API AUTORTFM_NO_ASAN void autortfm_record_masked_write(void* Ptr, uintptr_t Mask, int MaskWidthBits, int ValueSizeBytes)
{
	UE_AUTORTFM_HANDLE_NULL_WRITE(Ptr);
	FContext* Context = FContext::Get();

	char* IncrementablePtr = static_cast<char*>(Ptr);
	for(int i = 0; i < MaskWidthBits; i++)
	{
		if (Mask & (1u << i))
		{
			autortfm_record_write(IncrementablePtr, ValueSizeBytes);
		}

		IncrementablePtr += ValueSizeBytes;
	}
}

// Mark autortfm_lookup_function() with UE_AUTORTFM_NOAUTORTFM and use
// UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT to map the closed function to the
// open. We do this to prevent calls to autortfm_lookup_function() being wrapped
// with calls to autortfm_pre_open() and autortfm_post_open(), which is
// expensive for hot code like this.
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(autortfm_lookup_function, autortfm_lookup_function);
extern "C" UE_AUTORTFM_NOAUTORTFM UE_AUTORTFM_API void* autortfm_lookup_function(void* OriginalFunction, const char* Where)
{
	FContext* Context = FContext::Get();
    return FunctionMapLookup(OriginalFunction, Where);
}

extern "C" UE_AUTORTFM_API void autortfm_memcpy(void* Dst, const void* Src, size_t Size)
{
	FContext* Context = FContext::Get();
    Memcpy(Dst, Src, Size, Context);
}

extern "C" UE_AUTORTFM_API void autortfm_memmove(void* Dst, const void* Src, size_t Size)
{
	FContext* Context = FContext::Get();
    Memmove(Dst, Src, Size, Context);
}

extern "C" UE_AUTORTFM_API void autortfm_memset(void* Dst, int Value, size_t Size)
{
	FContext* Context = FContext::Get();
    Memset(Dst, Value, Size, Context);
}

extern "C" UE_AUTORTFM_API FORCENOINLINE void autortfm_report_error(const UE_AUTORTFM_TCHAR* const Message)
{
	FContext* const Context = FContext::Get();

	UE_CLOG(!Context->IsTransactional(), LogAutoRTFM, Fatal, TEXT("The function `autortfm_report_error` was called from outside a transact."));

	const ForTheRuntime::EAutoRTFMInternalAbortActionState InternalAbortAction = ForTheRuntime::GetInternalAbortAction();

    if (Message)
    {
		if (InternalAbortAction == ForTheRuntime::EAutoRTFMInternalAbortActionState::Crash)
		{
			UE_LOG(LogAutoRTFM, Fatal, TEXT("Transaction failing because of internal issue '%s'."), Message);
		}
		else
		{
			ensureMsgf(!ForTheRuntime::GetEnsureOnInternalAbort(), TEXT("Transaction failing because of internal issue '%s'."), Message);
		}
    }
    else
    {
		if (InternalAbortAction == ForTheRuntime::EAutoRTFMInternalAbortActionState::Crash)
		{
			UE_LOG(LogAutoRTFM, Fatal, TEXT("Transaction failing because of internal issue."));
		}
		else
		{
			ensureMsgf(!ForTheRuntime::GetEnsureOnInternalAbort(), TEXT("Transaction failing because of internal issue."));
		}
	}

	if (InternalAbortAction == ForTheRuntime::EAutoRTFMInternalAbortActionState::Abort)
	{
		Context->AbortByLanguageAndThrow();
	}
	else
	{
		TTask<void()> Task = [] { ensure(ForTheRuntime::SetAutoRTFMRuntime(ForTheRuntime::AutoRTFM_ForcedDisabled)); };
		Context->AbortTransactionWithPostAbortCallback(/* bIsClosed */ true, EContextStatus::AbortedByCascadingRetry, MoveTemp(Task));
	}
}

extern "C" UE_AUTORTFM_API void autortfm_unreachable(const UE_AUTORTFM_TCHAR* const Message)
{
	autortfm_report_error(Message);
}

extern "C" UE_AUTORTFM_API void autortfm_llvm_fail(const char* const Message)
{
	if (Message)
	{
		autortfm_report_error(ANSI_TO_TCHAR(Message));
	}
	else
	{
		autortfm_report_error(nullptr);
	}
}

extern "C" UE_AUTORTFM_API void autortfm_llvm_missing_function()
{
	if (ForTheRuntime::GetInternalAbortAction() == ForTheRuntime::EAutoRTFMInternalAbortActionState::Crash)
	{
		UE_LOG(LogAutoRTFM, Fatal, TEXT("Transaction failing because of missing function."));
	}
	else
	{
		ensureMsgf(!ForTheRuntime::GetEnsureOnInternalAbort(), TEXT("Transaction failing because of missing function."));
	}

	FContext* Context = FContext::Get();
    Context->AbortByLanguageAndThrow();
}

extern "C" UE_AUTORTFM_API void autortfm_llvm_alignment_error(FContext* Context, void* Ptr, size_t Alignment, const char* Message)
{
    AbortDueToBadAlignment(Context, Ptr, Alignment, Message);
}

extern "C" UE_AUTORTFM_API void autortfm_llvm_error(const char* Message)
{
	if (Message)
	{
		UE_LOG(LogAutoRTFM, Fatal, TEXT("Transaction failing because of LLVM issue '%s'."), ANSI_TO_TCHAR(Message));
	}
	else
	{
		UE_LOG(LogAutoRTFM, Fatal, TEXT("Transaction failing because of LLVM issue."));
	}
}

} // namespace AutoRTFM

#endif // defined(__AUTORTFM) && __AUTORTFM
