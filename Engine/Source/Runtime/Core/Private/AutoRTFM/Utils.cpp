// Copyright Epic Games, Inc. All Rights Reserved.

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "Utils.h"

#include "ContextInlines.h"
#include "BuildMacros.h"

#include <utility>

#if AUTORTFM_PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"  // TODO(SOL-7652): change to "WindowsHeader.h"
#include <dbghelp.h>
#else
#include <execinfo.h>
#endif


namespace AutoRTFM
{

std::string GetFunctionDescription(void* FunctionPtr)
{
#if AUTORTFM_PLATFORM_WINDOWS
    // This is gross, but it works. It's possible for someone to have SymInitialized before. But if they had, then this
    // will just fail. Also, this function is called in cases where we're failing, so it's ok if we do dirty things.
    SymInitialize(GetCurrentProcess(), nullptr, true);

    DWORD64 Displacement = 0;
    DWORD64 Address = reinterpret_cast<DWORD64>(FunctionPtr);
    char Buffer[sizeof(SYMBOL_INFO) + MAX_SYM_NAME * sizeof(TCHAR)];
    PSYMBOL_INFO Symbol = reinterpret_cast<PSYMBOL_INFO>(Buffer);
    Symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
    Symbol->MaxNameLen = MAX_SYM_NAME;
    if (SymFromAddr(GetCurrentProcess(), Address, &Displacement, Symbol))
    {
        return Symbol->Name;
    }
    else
    {
        return "<error getting description>";
    }
#else // AUTORTFM_PLATFORM_WINDOWS -> so !AUTORTFM_PLATFORM_WINDOWS
    char** const symbols = backtrace_symbols(&FunctionPtr, 1);
    std::string Name(*symbols);
    free(symbols);
    return Name;
#endif // AUTORTFM_PLATFORM_WINDOWS -> so !AUTORTFM_PLATFORM_WINDOWS
}

UE_AUTORTFM_API UE_AUTORTFM_FORCENOINLINE void ReportError(const char* Format, ...)
{
	FContext* const Context = FContext::Get();

	AUTORTFM_FATAL_IF(!Context->IsTransactional(), "AutoRTFM::ReportError() was called from outside a transaction");

	const ForTheRuntime::EAutoRTFMInternalAbortActionState InternalAbortAction = ForTheRuntime::GetInternalAbortAction();

	if (Format)
	{
		if (InternalAbortAction == ForTheRuntime::EAutoRTFMInternalAbortActionState::Crash)
		{
			va_list Args;
			va_start(Args, Format);
			AUTORTFM_FATAL_V(Format, Args);
			va_end(Args);
		}
		else
		{
			va_list Args;
			va_start(Args, Format);
			AUTORTFM_ENSURE_MSG_V(!ForTheRuntime::GetEnsureOnInternalAbort(), Format, Args);
			va_end(Args);
		}
	}
	else
	{
		if (InternalAbortAction == ForTheRuntime::EAutoRTFMInternalAbortActionState::Crash)
		{
			AUTORTFM_FATAL("Transaction failing because of internal issue");
		}
		else
		{
			AUTORTFM_ENSURE_MSG(!ForTheRuntime::GetEnsureOnInternalAbort(), "Transaction failing because of internal issue");
		}
	}

	if (InternalAbortAction == ForTheRuntime::EAutoRTFMInternalAbortActionState::Abort)
	{
		Context->AbortByLanguageAndThrow();
	}
	else
	{
		TTask<void()> Task = [] { AUTORTFM_ENSURE(ForTheRuntime::SetAutoRTFMRuntime(ForTheRuntime::AutoRTFM_ForcedDisabled)); };
		Context->AbortTransactionWithPostAbortCallback(EContextStatus::AbortedByCascadingRetry, std::move(Task));
	}
}

} // namespace AutoRTFM

#endif // defined(__AUTORTFM) && __AUTORTFM
