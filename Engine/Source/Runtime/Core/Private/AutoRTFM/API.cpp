// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM/AutoRTFM.h"
#include "AutoRTFM/Context.h"
#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "GenericPlatform/GenericPlatformCrashContext.h"
#include "HAL/Platform.h"
#include "Transaction.h"

#if UE_AUTORTFM
static_assert(UE_AUTORTFM_ENABLED, "AutoRTFM/API.cpp requires the compiler flag '-fautortfm'");
#endif

namespace
{
	// Move this to a local only and use functions to access this
#if UE_AUTORTFM_ENABLED_RUNTIME_BY_DEFAULT
	int GAutoRTFMRuntimeEnabled = AutoRTFM::ForTheRuntime::EAutoRTFMEnabledState::AutoRTFM_EnabledByDefault;
#else
	int GAutoRTFMRuntimeEnabled = AutoRTFM::ForTheRuntime::EAutoRTFMEnabledState::AutoRTFM_DisabledByDefault;
#endif // UE_AUTORTFM_ENABLED_RUNTIME_BY_DEFAULT

	int GAutoRTFMInternalAbortAction = AutoRTFM::ForTheRuntime::EAutoRTFMInternalAbortActionState::Crash;

	int GAutoRTFMRetryTransactions = AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry;

	static constexpr AutoRTFM::EMemoryValidationLevel GDefaultMemoryValidationLevel = AutoRTFM::EMemoryValidationLevel::Disabled;

	// Note: GMemoryValidationLevel should never be EMemoryValidationLevel::Default.
	// EMemoryValidationLevel::Default is a special enumerator that can be used
	// in the public API to map to GDefaultMemoryValidationLevel.
	int GMemoryValidationLevel = static_cast<int>(GDefaultMemoryValidationLevel);
	
	bool GMemoryValidationThrottlingEnabled = true;
	bool GMemoryValidationStatisticsEnabled = true;

	bool GAutoRTFMEnsureOnInternalAbort = true;

	// A linked-list of open->closed function tables populated by
	// autortfm_register_open_to_closed_functions(). This is consumed by
	// ProcessAllPendingOpenToClosedRegistrations() when autortfm_initialize()
	// is called.
	autortfm_open_to_closed_table* GPendingOpenToClosedRegistrations = nullptr;

	void OnIsAutoRTFMEnabledChanged()
	{
		const bool bEnabled = AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled();
		UE_LOG(LogAutoRTFM, Log, TEXT("AutoRTFM: %s"), bEnabled ? TEXT("enabled") : TEXT("disabled"));
		FGenericCrashContext::SetGameData(TEXT("IsAutoRTFMRuntimeEnabled"), bEnabled ? TEXT("true") : TEXT("false"));
	}

	void OnAutoRTFMRetryTransactionsChanged()
	{
		switch (GAutoRTFMRetryTransactions)
		{
		case AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry:
			UE_LOG(LogAutoRTFM, Log, TEXT("AutoRTFM Retry Transactions: disabled"));
			return FGenericCrashContext::SetGameData(TEXT("AutoRTFMRetryTransactionState"), TEXT("NoRetry"));
		case AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::RetryNonNested:
			UE_LOG(LogAutoRTFM, Log, TEXT("AutoRTFM Retry Transactions: retry-non-nested"));
			return FGenericCrashContext::SetGameData(TEXT("AutoRTFMRetryTransactionState"), TEXT("RetryNonNested"));
		case AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::RetryNestedToo:
			UE_LOG(LogAutoRTFM, Log, TEXT("AutoRTFM Retry Transactions: retry-nested-too"));
			return FGenericCrashContext::SetGameData(TEXT("AutoRTFMRetryTransactionState"), TEXT("RetryNestedToo"));
		}
	}

	void OnAutoRTFMMemoryValidationLevelChanged()
	{
		if (GMemoryValidationLevel == static_cast<int>(AutoRTFM::EMemoryValidationLevel::Default))
		{
			// Map EMemoryValidationLevel::Default to GDefaultMemoryValidationLevel.
			GMemoryValidationLevel = static_cast<int>(GDefaultMemoryValidationLevel);
		}

		switch (static_cast<AutoRTFM::EMemoryValidationLevel>(GMemoryValidationLevel))
		{
		case AutoRTFM::EMemoryValidationLevel::Disabled:
			UE_LOG(LogAutoRTFM, Log, TEXT("AutoRTFM Memory Validation: disabled"));
			return FGenericCrashContext::SetGameData(TEXT("AutoRTFMMemoryValidationLevel"), TEXT("Disabled"));
		case AutoRTFM::EMemoryValidationLevel::Warn:
			UE_LOG(LogAutoRTFM, Log, TEXT("AutoRTFM Memory Validation: enabled as warning"));
			return FGenericCrashContext::SetGameData(TEXT("AutoRTFMMemoryValidationLevel"), TEXT("Warn"));
		case AutoRTFM::EMemoryValidationLevel::Error:
			UE_LOG(LogAutoRTFM, Log, TEXT("AutoRTFM Memory Validation: enabled as error"));
			return FGenericCrashContext::SetGameData(TEXT("AutoRTFMMemoryValidationLevel"), TEXT("Enabled"));
		}
	}

	void OnAutoRTFMMemoryValidationThrottlingChanged()
	{
		const TCHAR* Text = GMemoryValidationThrottlingEnabled ? TEXT("true") : TEXT("false");
		UE_LOG(LogAutoRTFM, Log, TEXT("AutoRTFM Memory Validation Throttling Enabled: %s"), Text);
		return FGenericCrashContext::SetGameData(TEXT("AutoRTFMMemoryValidationThrottlingEnabled"), Text);
	}

	void OnAutoRTFMMemoryValidationStatisticsChanged()
	{
		const TCHAR* Text = GMemoryValidationStatisticsEnabled ? TEXT("true") : TEXT("false");
		UE_LOG(LogAutoRTFM, Log, TEXT("AutoRTFM Memory Validation Statistics Enabled: %s"), Text);
		return FGenericCrashContext::SetGameData(TEXT("AutoRTFMMemoryValidationStatisticsEnabled"), Text);
	}
}

namespace AutoRTFM
{
	namespace Testing
	{
		UE_AUTORTFM_API ForTheRuntime::EAutoRTFMEnabledState ForceSetAutoRTFMRuntime(ForTheRuntime::EAutoRTFMEnabledState State)
		{
			const int Original = GAutoRTFMRuntimeEnabled;
			GAutoRTFMRuntimeEnabled = State;
			return static_cast<ForTheRuntime::EAutoRTFMEnabledState>(Original);
		}
	} // Testing
} // AutoRTFM

#if UE_AUTORTFM
FString GAutoRTFM;

void OnAutoRTFMCVarChanged()
{
	if (GAutoRTFM.ToLower() == "forceon")
	{
		AutoRTFM::ForTheRuntime::SetAutoRTFMRuntime(AutoRTFM::ForTheRuntime::AutoRTFM_ForcedEnabled);
	}
	else if (GAutoRTFM.ToLower() == "forceoff")
	{
		AutoRTFM::ForTheRuntime::SetAutoRTFMRuntime(AutoRTFM::ForTheRuntime::AutoRTFM_ForcedDisabled);
	}
	else if (GAutoRTFM == "1") // The CVar system converts On to '1'.
	{
		AutoRTFM::ForTheRuntime::SetAutoRTFMRuntime(AutoRTFM::ForTheRuntime::AutoRTFM_Enabled);
	}
	else if (GAutoRTFM == "0") // The CVar system converts Off to '0'.
	{
		AutoRTFM::ForTheRuntime::SetAutoRTFMRuntime(AutoRTFM::ForTheRuntime::AutoRTFM_Disabled);
	}
	else if (GAutoRTFM == "2")
	{
		AutoRTFM::ForTheRuntime::SetAutoRTFMRuntime(AutoRTFM::ForTheRuntime::AutoRTFM_ForcedDisabled);
	}
	else if (GAutoRTFM == "3")
	{
		AutoRTFM::ForTheRuntime::SetAutoRTFMRuntime(AutoRTFM::ForTheRuntime::AutoRTFM_ForcedEnabled);
	}
	else
	{
		UE_LOG(LogAutoRTFM, Fatal, TEXT("'AutoRTFMRuntimeEnabled' CVar was set to '%s' which is not one of 'ForceOn', 'ForceOff', 'On', or 'Off'!"), *GAutoRTFM);
	}
}

static FAutoConsoleVariableRef CVarAutoRTFMRuntimeEnabled(
	TEXT("AutoRTFMRuntimeEnabled"),
	GAutoRTFM,
	TEXT("Enables the AutoRTFM runtime"),
	FConsoleVariableDelegate::CreateLambda([] (IConsoleVariable*) { OnAutoRTFMCVarChanged(); }),
	ECVF_Default
);

static FAutoConsoleVariableRef CVarAutoRTFMRetryTransactions(
	TEXT("AutoRTFMRetryTransactions"),
	GAutoRTFMRetryTransactions,
	TEXT("Enables the AutoRTFM sanitizer-like mode where we can force an abort-and-retry on transactions (useful to test abort codepaths work as intended)"),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*) { OnAutoRTFMRetryTransactionsChanged(); }),
	ECVF_Default
);

static FAutoConsoleVariableRef CVarAutoRTFMMemoryValidationLevel(
	TEXT("AutoRTFMMemoryValidationLevel"),
	GMemoryValidationLevel,
	TEXT("Detects potential memory corruption due to writes made both by a transaction and open-code"),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*) { OnAutoRTFMMemoryValidationLevelChanged(); }),
	ECVF_Default
);

static FAutoConsoleVariableRef CVarAutoRTFMMemoryValidationThrottlingEnabled(
	TEXT("AutoRTFMMemoryValidationThrottlingEnabled"),
	GMemoryValidationThrottlingEnabled,
	TEXT("Automatically skips memory validation on opens if validation is taking an excessive amount of time"),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*) { OnAutoRTFMMemoryValidationThrottlingChanged(); }),
	ECVF_Default
);

static FAutoConsoleVariableRef CVarAutoRTFMMemoryValidationStatisticsEnabled(
	TEXT("AutoRTFMMemoryValidationStatisticsEnabled"),
	GMemoryValidationStatisticsEnabled,
	TEXT("Disable logging of memory validation statistics"),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*) { OnAutoRTFMMemoryValidationStatisticsChanged(); }),
	ECVF_Default
);

FString GAutoRTFMInternalAbortActionStr;

void OnAutoRTFMInternalAbortActionCVarChanged()
{
	if (GAutoRTFMInternalAbortActionStr.ToLower() == "crash")
	{
		AutoRTFM::ForTheRuntime::SetInternalAbortAction(AutoRTFM::ForTheRuntime::EAutoRTFMInternalAbortActionState::Crash);
	}
	else if (GAutoRTFMInternalAbortActionStr.ToLower() == "retry")
	{
		AutoRTFM::ForTheRuntime::SetInternalAbortAction(AutoRTFM::ForTheRuntime::EAutoRTFMInternalAbortActionState::Retry);
	}
	else if (GAutoRTFMInternalAbortActionStr.ToLower() == "abort")
	{
		AutoRTFM::ForTheRuntime::SetInternalAbortAction(AutoRTFM::ForTheRuntime::EAutoRTFMInternalAbortActionState::Abort);
	}
	else
	{
		UE_LOG(LogAutoRTFM, Fatal, TEXT("'AutoRTFMInternalAbortAction' CVar was set to '%s' which is not one of 'Crash', 'Retry', or 'Abort'!"), *GAutoRTFMInternalAbortActionStr);
	}
}

static FAutoConsoleVariableRef CVarAutoRTFMInternalAbortAction(
	TEXT("AutoRTFMInternalAbortAction"),
	GAutoRTFMInternalAbortActionStr,
	TEXT("If true when we hit an AutoRTFM issue assert over ensuring"),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*) { OnAutoRTFMInternalAbortActionCVarChanged(); })
);

static FDelayedAutoRegisterHelper DelayedAutoRegister(EDelayedRegisterRunPhase::EndOfEngineInit, []
	{
		OnIsAutoRTFMEnabledChanged();
		OnAutoRTFMRetryTransactionsChanged();
		OnAutoRTFMMemoryValidationLevelChanged();
		OnAutoRTFMMemoryValidationThrottlingChanged();
		OnAutoRTFMMemoryValidationStatisticsChanged();
	});
#endif

namespace AutoRTFM
{
	namespace ForTheRuntime
	{
		bool SetAutoRTFMRuntime(EAutoRTFMEnabledState State)
		{
			// #noop if AutoRTFM is not compiled in
#if UE_AUTORTFM
			auto Stringify = [](int Query) -> const TCHAR*
			{
				switch (Query)
				{
				default:
					InternalUnreachable();
#define HANDLE_CASE(x) case x: return TEXT(#x)
				HANDLE_CASE(EAutoRTFMEnabledState::AutoRTFM_ForcedEnabled);
				HANDLE_CASE(EAutoRTFMEnabledState::AutoRTFM_ForcedDisabled);
				HANDLE_CASE(EAutoRTFMEnabledState::AutoRTFM_OverriddenEnabled);
				HANDLE_CASE(EAutoRTFMEnabledState::AutoRTFM_OverriddenDisabled);
				HANDLE_CASE(EAutoRTFMEnabledState::AutoRTFM_Enabled);
				HANDLE_CASE(EAutoRTFMEnabledState::AutoRTFM_Disabled);
				HANDLE_CASE(EAutoRTFMEnabledState::AutoRTFM_EnabledByDefault);
				HANDLE_CASE(EAutoRTFMEnabledState::AutoRTFM_DisabledByDefault);
#undef HANDLE_CASE
				}
			};

			auto DoIgnoreLog = [&](int State, int Stored)
			{
				UE_LOG(LogAutoRTFM, Log, TEXT("Ignoring changing AutoRTFM runtime state to '%s' as it was previously set to '%s'."), Stringify(State), Stringify(Stored));
			};

			switch (GAutoRTFMRuntimeEnabled)
			{
			default:
				break;
			case EAutoRTFMEnabledState::AutoRTFM_ForcedEnabled:
			case EAutoRTFMEnabledState::AutoRTFM_ForcedDisabled:
				DoIgnoreLog(State, GAutoRTFMRuntimeEnabled);
				return false;
			}
			
			switch (GAutoRTFMRuntimeEnabled)
			{
			default:
				break;
			case EAutoRTFMEnabledState::AutoRTFM_OverriddenEnabled:
			case EAutoRTFMEnabledState::AutoRTFM_OverriddenDisabled:
				if ((State == EAutoRTFMEnabledState::AutoRTFM_Enabled) ||
					(State == EAutoRTFMEnabledState::AutoRTFM_Disabled) ||
					(State == EAutoRTFMEnabledState::AutoRTFM_EnabledByDefault) ||
					(State == EAutoRTFMEnabledState::AutoRTFM_DisabledByDefault))
				{
					DoIgnoreLog(State, GAutoRTFMRuntimeEnabled);
					return false;
				}
			case EAutoRTFMEnabledState::AutoRTFM_Enabled:
			case EAutoRTFMEnabledState::AutoRTFM_Disabled:
				if ((State == EAutoRTFMEnabledState::AutoRTFM_EnabledByDefault) ||
					(State == EAutoRTFMEnabledState::AutoRTFM_DisabledByDefault))
				{
					DoIgnoreLog(State, GAutoRTFMRuntimeEnabled);
					return false;
				}
			}

			GAutoRTFMRuntimeEnabled = State;

			OnIsAutoRTFMEnabledChanged();

			return true;
#else
			return false;
#endif
		}

		bool IsAutoRTFMRuntimeEnabled()
		{
			// #noop if AutoRTFM is not compiled in
#if UE_AUTORTFM
			switch (GAutoRTFMRuntimeEnabled)
			{
			default:
				return false;
			case EAutoRTFMEnabledState::AutoRTFM_Enabled:
			case EAutoRTFMEnabledState::AutoRTFM_ForcedEnabled:
			case EAutoRTFMEnabledState::AutoRTFM_OverriddenEnabled:
			case EAutoRTFMEnabledState::AutoRTFM_EnabledByDefault:
				return true;
			}
#else
			return false;
#endif
		}

		void SetInternalAbortAction(EAutoRTFMInternalAbortActionState State)
		{
			GAutoRTFMInternalAbortAction = State;
		}

		EAutoRTFMInternalAbortActionState GetInternalAbortAction()
		{
			return static_cast<EAutoRTFMInternalAbortActionState>(GAutoRTFMInternalAbortAction);
		}

		
		bool GetEnsureOnInternalAbort()
		{
			return GAutoRTFMEnsureOnInternalAbort;
		}

		void SetEnsureOnInternalAbort(bool bEnabled)
		{
			GAutoRTFMEnsureOnInternalAbort = bEnabled;
		}

		void SetRetryTransaction(EAutoRTFMRetryTransactionState State)
		{
#if UE_AUTORTFM
			GAutoRTFMRetryTransactions = State;
			OnAutoRTFMRetryTransactionsChanged();
#endif
		}

		EAutoRTFMRetryTransactionState GetRetryTransaction()
		{
#if UE_AUTORTFM
			return static_cast<EAutoRTFMRetryTransactionState>(GAutoRTFMRetryTransactions);
#else
			return NoRetry;
#endif
		}

		bool ShouldRetryNonNestedTransactions()
		{
#if UE_AUTORTFM
			switch (GAutoRTFMRetryTransactions)
			{
			default:
				return false;
			case EAutoRTFMRetryTransactionState::RetryNonNested:
			case EAutoRTFMRetryTransactionState::RetryNestedToo:
				return true;
			}
#else
			return false;
#endif
		}

		bool ShouldRetryNestedTransactionsToo()
		{
#if UE_AUTORTFM
			switch (GAutoRTFMRetryTransactions)
			{
			default:
				return false;
			case EAutoRTFMRetryTransactionState::RetryNestedToo:
				return true;
			}
#else
			return false;
#endif
		}

		EMemoryValidationLevel GetMemoryValidationLevel()
		{
#if UE_AUTORTFM
			return static_cast<EMemoryValidationLevel>(GMemoryValidationLevel);
#else
			return EMemoryValidationLevel::Disabled;
#endif
		}

		void SetMemoryValidationLevel(EMemoryValidationLevel Level)
		{
#if UE_AUTORTFM
			GMemoryValidationLevel = static_cast<int>(
				Level == EMemoryValidationLevel::Default ? GDefaultMemoryValidationLevel : Level);
#endif
		}

		bool GetMemoryValidationThrottlingEnabled()
		{
#if UE_AUTORTFM
			return GMemoryValidationThrottlingEnabled;
#else
			return false;
#endif
		}

		void SetMemoryValidationThrottlingEnabled(bool bEnabled)
		{
#if UE_AUTORTFM
			GMemoryValidationThrottlingEnabled = bEnabled;
#endif
		}

		bool GetMemoryValidationStatisticsEnabled()
		{
#if UE_AUTORTFM
			return GMemoryValidationStatisticsEnabled;
#else
			return false;
#endif
		}

		void SetMemoryValidationStatisticsEnabled(bool bEnabled)
		{
#if UE_AUTORTFM
			GMemoryValidationStatisticsEnabled = bEnabled;
#endif
		}

		UE_AUTORTFM_ALWAYS_OPEN void DebugBreakIfMemoryValidationFails()
		{
#if UE_AUTORTFM
			// Check memory validation is enabled, otherwise we won't have a
			// hash to compare against.
			ASSERT(GetMemoryValidationLevel() == EMemoryValidationLevel::Error ||
				GetMemoryValidationLevel() == EMemoryValidationLevel::Warn);
			if (FTransaction* Transaction = AutoRTFM::FContext::Get()->GetMaterializedTransaction()) {
				Transaction->DebugBreakIfMemoryValidationFails();
			}
#endif
		}

	}
}

#if (defined(__AUTORTFM_ENABLED) && __AUTORTFM_ENABLED)
#include "AutoRTFM/AutoRTFMConstants.h"
#include "CallNest.h"
#include "Context.h"
#include "ContextInlines.h"
#include "ContextStatus.h"
#include "FunctionMapInlines.h"
#include "TransactionInlines.h"
#include "Toggles.h"
#include "Utils.h"

#include "Templates/Tuple.h"

// This is the implementation of the AutoRTFM.h API. Ideally, functions here should just delegate to some internal API.
// For now, I have these functions also perform some error checking.

#define AUTORTFM_CORE_API [[clang::autortfm_core_api]]

namespace AutoRTFM
{

namespace
{

// Internal closed-variant implementations.
AUTORTFM_CORE_API bool RTFM_autortfm_is_transactional()
{
	return true;
}

AUTORTFM_CORE_API autortfm_result RTFM_autortfm_transact(void (*UninstrumentedWork)(void*), void (*InstrumentedWork)(void*), void* Arg)
{
	FContext* Context = FContext::Get();
	return static_cast<autortfm_result>(Context->Transact(UninstrumentedWork, InstrumentedWork, Arg));
}

UE_AUTORTFM_FORCEINLINE autortfm_result TransactThenOpenImpl(void (*UninstrumentedWork)(void*), void* Arg, const void* ReturnAddress)
{
	return static_cast<autortfm_result>(
		AutoRTFM::Transact([&]
		{
			autortfm_open(UninstrumentedWork, Arg, ReturnAddress);
		}));
}

AUTORTFM_CORE_API autortfm_result RTFM_autortfm_transact_then_open(void (*UninstrumentedWork)(void*), void (*InstrumentedWork)(void*), void* Arg, const void* ReturnAddress)
{
	return TransactThenOpenImpl(UninstrumentedWork, Arg, ReturnAddress);
}

AUTORTFM_CORE_API void RTFM_autortfm_commit(void (*UninstrumentedWork)(void*), void (*InstrumentedWork)(void*), void* Arg)
{
	autortfm_result Result = autortfm_transact(UninstrumentedWork, InstrumentedWork, Arg);
	UE_CLOG(Result != autortfm_committed, LogAutoRTFM, Fatal, TEXT("Unexpected transaction result: %u."), Result);
}

AUTORTFM_CORE_API void RTFM_autortfm_abort()
{
	FContext* Context = FContext::Get();
	Context->AbortByRequestAndThrow();
}

AUTORTFM_CORE_API void RTFM_autortfm_start_transaction()
{
	UE_LOG(LogAutoRTFM, Fatal, TEXT("The function `autortfm_start_transaction` was called from closed code."));
}

AUTORTFM_CORE_API void RTFM_autortfm_commit_transaction()
{
	UE_LOG(LogAutoRTFM, Fatal, TEXT("The function `RTFM_autortfm_commit_transaction` was called from closed code."));
}

AUTORTFM_CORE_API void RTFM_autortfm_abort_transaction()
{
	FContext* const Context = FContext::Get();
	Context->AbortTransaction(EContextStatus::AbortedByRequest);
}

AUTORTFM_CORE_API void RTFM_autortfm_clear_transaction_status()
{
	UE_LOG(LogAutoRTFM, Fatal, TEXT("The function `autortfm_clear_transaction_status` was called from closed code."));
	AutoRTFM::InternalUnreachable();
}

AUTORTFM_CORE_API autortfm_status RTFM_autortfm_close(void (*UninstrumentedWork)(void*), void (*InstrumentedWork)(void*), void* Arg)
{
	FContext* const Context = FContext::Get();

	if (LIKELY(InstrumentedWork))
	{
		InstrumentedWork(Arg);
	}
	else
	{
		FString Message = FString::Printf(TEXT("Could not find function %p '%s' where '%s'."), UninstrumentedWork, *GetFunctionDescription(UninstrumentedWork), ANSI_TO_TCHAR("autortfm_close"));
		autortfm_report_error(*Message);
	}

	return static_cast<autortfm_status>(Context->GetStatus());
}

extern "C" UE_AUTORTFM_NOAUTORTFM UE_AUTORTFM_API void autortfm_pre_open(autortfm_memory_validation_level MemoryValidationLevel)
{
	if (FTransaction* Transaction = FContext::Get()->GetCurrentTransaction())
	{
		AutoRTFM::EMemoryValidationLevel Level
			= MemoryValidationLevel == autortfm_memory_validation_level_default
			? ForTheRuntime::GetMemoryValidationLevel()
			: static_cast<AutoRTFM::EMemoryValidationLevel>(MemoryValidationLevel);
		Transaction->SetOpenActive(Level, PLATFORM_RETURN_ADDRESS());
	}
}

extern "C" UE_AUTORTFM_NOAUTORTFM UE_AUTORTFM_API void autortfm_post_open()
{
	if (FTransaction* Transaction = FContext::Get()->GetCurrentTransaction())
	{
		if (Transaction->IsOpenActive())  // Transaction may have been aborted.
		{
			Transaction->SetClosedActive();
		}
	}
}

extern "C" UE_AUTORTFM_NOAUTORTFM UE_AUTORTFM_API void autortfm_pre_static_local_initializer()
{
	if (FContext* Context = FContext::Get())
	{
		Context->EnteringStaticLocalInitializer();
	}
}

extern "C" UE_AUTORTFM_NOAUTORTFM UE_AUTORTFM_API void autortfm_post_static_local_initializer()
{
	if (FContext* Context = FContext::Get())
	{
		Context->LeavingStaticLocalInitializer();
	}
}

AUTORTFM_CORE_API void RTFM_autortfm_open(autortfm_memory_validation_level MemoryValidationLevel, void (*Work)(void*), void* Arg, const void* ReturnAddress)
{
	FTransaction* Transaction = FContext::Get()->GetCurrentTransaction();
	if (Transaction)
	{
		AutoRTFM::EMemoryValidationLevel Level
			= MemoryValidationLevel == autortfm_memory_validation_level_default
			? ForTheRuntime::GetMemoryValidationLevel()
			: static_cast<AutoRTFM::EMemoryValidationLevel>(MemoryValidationLevel);
		Transaction->SetOpenActive(Level, ReturnAddress);
	}

	Work(Arg);

	FContext* Context = FContext::Get();
	if (Transaction == Context->GetCurrentTransaction() && Transaction->IsOpenActive())  // Transaction may have been aborted.
	{
		Transaction->SetClosedActive();
	}

	if (Context->IsAborting())
	{
		Context->Throw();
	}
}

AUTORTFM_CORE_API void RTFM_autortfm_record_open_write_err(void*, size_t)
{
	UE_LOG(LogAutoRTFM, Fatal, TEXT("The function `autortfm_record_open_write` was called from closed code."));
}

AUTORTFM_CORE_API void RTFM_CascadingAbortTransactionInternal(TTask<void()>&& RunAfterAbort)
{
	FContext* const Context = FContext::Get();
	ASSERT(Context->GetStatus() == EContextStatus::OnTrack);
	Context->AbortTransactionWithPostAbortCallback(EContextStatus::AbortedByCascadingAbort, MoveTemp(RunAfterAbort));
}

AUTORTFM_CORE_API void RTFM_CascadingRetryTransactionInternal(TTask<void()> && RunAfterAbortBeforeRetryWork)
{
	FContext* Context = FContext::Get();
	ASSERT(Context->GetStatus() == EContextStatus::OnTrack);
	Context->AbortTransactionWithPostAbortCallback(EContextStatus::AbortedByCascadingRetry, MoveTemp(RunAfterAbortBeforeRetryWork));
}

AUTORTFM_CORE_API void RTFM_OnCommitInternal(TTask<void()> && Work)
{
	FContext* Context = FContext::Get();
	ASSERT(Context->GetStatus() == EContextStatus::OnTrack);
	Context->GetCurrentTransaction()->DeferUntilCommit(MoveTemp(Work));
}

AUTORTFM_CORE_API void RTFM_OnAbortInternal(TTask<void()>&& Work)
{
	FContext* Context = FContext::Get();
	ASSERT(Context->GetStatus() == EContextStatus::OnTrack);
	Context->GetCurrentTransaction()->DeferUntilAbort(MoveTemp(Work));
}

AUTORTFM_CORE_API void RTFM_PushOnCommitHandlerInternal(const void* Key, TTask<void()>&& Work)
{
	FContext* Context = FContext::Get();
	ASSERT(Context->GetStatus() == EContextStatus::OnTrack);
	Context->GetCurrentTransaction()->PushDeferUntilCommitHandler(Key, MoveTemp(Work));
}

AUTORTFM_CORE_API void RTFM_PopOnCommitHandlerInternal(const void* Key)
{
	FContext* Context = FContext::Get();
	ASSERT(Context->GetStatus() == EContextStatus::OnTrack);
	Context->GetCurrentTransaction()->PopDeferUntilCommitHandler(Key);
}

AUTORTFM_CORE_API void RTFM_PopAllOnCommitHandlersInternal(const void* Key)
{
	FContext* Context = FContext::Get();
	ASSERT(Context->GetStatus() == EContextStatus::OnTrack);
	Context->GetCurrentTransaction()->PopAllDeferUntilCommitHandlers(Key);
}

AUTORTFM_CORE_API void RTFM_PushOnAbortHandlerInternal(const void* Key, TTask<void()>&& Work)
{
	FContext* Context = FContext::Get();
	ASSERT(Context->GetStatus() == EContextStatus::OnTrack);
	Context->GetCurrentTransaction()->PushDeferUntilAbortHandler(Key, MoveTemp(Work));
}

AUTORTFM_CORE_API void RTFM_PopOnAbortHandlerInternal(const void* Key)
{
	FContext* Context = FContext::Get();
	ASSERT(Context->GetStatus() == EContextStatus::OnTrack);
	Context->GetCurrentTransaction()->PopDeferUntilAbortHandler(Key);
}

AUTORTFM_CORE_API void RTFM_PopAllOnAbortHandlersInternal(const void* Key)
{
	FContext* Context = FContext::Get();
	ASSERT(Context->GetStatus() == EContextStatus::OnTrack);
	Context->GetCurrentTransaction()->PopAllDeferUntilAbortHandlers(Key);
}

AUTORTFM_CORE_API void RTFM_autortfm_on_commit(void (*Work)(void*), void* Arg)
{
	RTFM_OnCommitInternal([Work, Arg] { Work(Arg); });
}

AUTORTFM_CORE_API void RTFM_autortfm_on_abort(void (*Work)(void*), void* Arg)
{
	RTFM_OnAbortInternal([Work, Arg] { Work(Arg); });
}

AUTORTFM_CORE_API void RTFM_autortfm_push_on_abort_handler(const void* Key, void (*Work)(void*), void* Arg)
{
	RTFM_PushOnAbortHandlerInternal(Key, [Work, Arg] { Work(Arg); });
}

AUTORTFM_CORE_API void RTFM_autortfm_pop_on_abort_handler(const void* Key)
{
	RTFM_PopOnAbortHandlerInternal(Key);
}

AUTORTFM_CORE_API void* RTFM_autortfm_did_allocate(void* Ptr, size_t Size)
{
	FContext* Context = FContext::Get();
	Context->DidAllocate(Ptr, Size);
	return Ptr;
}

AUTORTFM_CORE_API void RTFM_autortfm_did_free(void* Ptr)
{
	// We should never-ever-ever actually free memory from within closed code of
	// a transaction.
	AutoRTFM::InternalUnreachable();
}

AUTORTFM_CORE_API bool IsAutoRTFMInitialized()
{
	return FContext::Get() != nullptr;
}

// Consume the GPendingOpenToClosedRegistrations linked list to register the
// open -> closed functions. This is done via a linked-list to avoid heap
// allocations before AutoRTFM is initialized.
AUTORTFM_CORE_API void ProcessAllPendingOpenToClosedRegistrations()
{
	ASSERT(IsAutoRTFMInitialized());

	while (autortfm_open_to_closed_table* Table = GPendingOpenToClosedRegistrations)
	{
		for (const autortfm_open_to_closed_mapping* Mapping = Table->Mappings; Mapping->Open; Mapping++)
		{
			UE_LOG(LogAutoRTFM, Verbose, TEXT("Registering open %p -> %p"), Mapping->Open, Mapping->Closed);
			FunctionMapAdd(Mapping->Open, Mapping->Closed);
		}
		GPendingOpenToClosedRegistrations = Table->Next;
	}
}

}  // anonymous namespace

// The AutoRTFM public API.

extern "C" void autortfm_initialize(const autortfm_extern_api* ExternAPI)
{
	ensureMsgf(!FContext::Get(), TEXT("AutoRTFM initialized twice"));
	ASSERT(ExternAPI);
	ASSERT(ExternAPI->Allocate);
	ASSERT(ExternAPI->AllocateZeroed);
	ASSERT(ExternAPI->Reallocate);
	ASSERT(ExternAPI->Free);
	GExternAPI = *ExternAPI;
	FContext::Create();
	ProcessAllPendingOpenToClosedRegistrations();
}

// Each function will be forked by the compiler into an open and closed variant.
// autortfm_is_closed() is used to branch to the closed variants declared above.
extern "C" bool autortfm_is_transactional()
{
	if (autortfm_is_closed())
	{
		return RTFM_autortfm_is_transactional();
	}

	if (ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		FContext* Context = FContext::Get();
		return Context && Context->IsTransactional();
	}

	return false;
}

extern "C" bool autortfm_is_committing_or_aborting()
{
	if (ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		FContext* Context = FContext::Get();
		return Context && Context->IsCommittingOrAborting();
	}

	return false;
}

extern "C" autortfm_result autortfm_transact(void (*UninstrumentedWork)(void*), void (*InstrumentedWork)(void*), void* Arg)
{
	if (autortfm_is_closed())
	{
		return RTFM_autortfm_transact(UninstrumentedWork, InstrumentedWork, Arg);
	}

	if (ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
	    return static_cast<autortfm_result>(FContext::Get()->Transact(UninstrumentedWork, InstrumentedWork, Arg));
	}

	(*UninstrumentedWork)(Arg);
	return autortfm_committed;
}

extern "C" autortfm_result autortfm_transact_then_open(void (*UninstrumentedWork)(void*), void (*InstrumentedWork)(void*), void* Arg)
{
	if (autortfm_is_closed())
	{
		return RTFM_autortfm_transact_then_open(UninstrumentedWork, InstrumentedWork, Arg, PLATFORM_RETURN_ADDRESS());
	}

	return TransactThenOpenImpl(UninstrumentedWork, Arg, PLATFORM_RETURN_ADDRESS());
}

extern "C" void autortfm_commit(void (*UninstrumentedWork)(void*), void (*InstrumentedWork)(void*), void* Arg)
{
	if (autortfm_is_closed())
	{
		return RTFM_autortfm_commit(UninstrumentedWork, InstrumentedWork, Arg);
	}

    autortfm_result Result = autortfm_transact(UninstrumentedWork, InstrumentedWork, Arg);
	UE_CLOG(Result != autortfm_committed, LogAutoRTFM, Fatal, TEXT("Unexpected transaction result: %u."), Result);
}

extern "C" void autortfm_abort()
{
	if (autortfm_is_closed())
	{
		return RTFM_autortfm_abort();
	}

	UE_CLOG(!FContext::Get()->IsTransactional(), LogAutoRTFM, Fatal, TEXT("The function `autortfm_abort` was called from outside a transaction."));
	FContext::Get()->AbortByRequestAndThrow();
}

extern "C" bool autortfm_start_transaction()
{
	if (autortfm_is_closed())
	{
		RTFM_autortfm_start_transaction();
		return false;
	}

	FContext* Context = FContext::Get();
	UE_CLOG(!Context->IsTransactional(), LogAutoRTFM, Fatal, TEXT("The function `autortfm_start_transaction` was called from outside a transact."));
	Context->StartTransaction(ForTheRuntime::GetMemoryValidationLevel());
	return true;
}

extern "C" autortfm_result autortfm_commit_transaction()
{
	if (autortfm_is_closed())
	{
		RTFM_autortfm_commit_transaction();
		return autortfm_aborted_by_language;
	}

	UE_CLOG(!FContext::Get()->IsTransactional(), LogAutoRTFM, Fatal, TEXT("The function `autortfm_commit_transaction` was called from outside a transact."));
	return static_cast<autortfm_result>(FContext::Get()->CommitTransaction());
}

extern "C" void autortfm_abort_transaction()
{
	ASSERT(autortfm_is_closed()); // RollbackTransaction should be used when in the open.
	RTFM_autortfm_abort_transaction();
}

extern "C" autortfm_result autortfm_rollback_transaction()
{
	ASSERT(!autortfm_is_closed()); // AbortTransaction should be used when in the closed.
	FContext* const Context = FContext::Get();
	UE_CLOG(!Context->IsTransactional(), LogAutoRTFM, Fatal, TEXT("The function `autortfm_abort_transaction` was called from outside a transact."));
	return static_cast<autortfm_result>(Context->RollbackTransaction(EContextStatus::AbortedByRequest));
}

extern "C" autortfm_result autortfm_cascading_rollback_transaction()
{
	ASSERT(!autortfm_is_closed());

	FContext* const Context = FContext::Get();
	UE_CLOG(!Context->IsTransactional(), LogAutoRTFM, Fatal, TEXT("The function `autortfm_cascading_rollback_transaction` was called from outside a transact."));
	return static_cast<autortfm_result>(Context->RollbackTransaction(EContextStatus::AbortedByCascadingAbort));
}

extern "C" void autortfm_clear_transaction_status()
{
	if (autortfm_is_closed())
	{
		return RTFM_autortfm_clear_transaction_status();
	}

	ASSERT(FContext::Get()->IsAborting());
	FContext::Get()->ClearTransactionStatus();
}

extern "C" autortfm_status autortfm_get_context_status()
{
	return static_cast<autortfm_status>(FContext::Get()->GetStatus());
}

extern "C" UE_AUTORTFM_NOAUTORTFM bool autortfm_is_aborting()
{
	if (ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		return FContext::Get()->IsAborting();
	}

	return false;
}

extern "C" UE_AUTORTFM_NOAUTORTFM bool autortfm_current_nest_throw()
{
	FContext::Get()->Throw();
	return true;
}

extern "C" void autortfm_open_explicit_validation(autortfm_memory_validation_level ValidationLevel, void (*Work)(void*), void* Arg, const void* ReturnAddress)
{
	if (autortfm_is_closed())
	{
		return RTFM_autortfm_open(ValidationLevel, Work, Arg, ReturnAddress);
	}

	Work(Arg);
}

extern "C" void autortfm_open(void (*Work)(void*), void* Arg, const void* ReturnAddress)
{
	if (autortfm_is_closed())
	{
		return RTFM_autortfm_open(autortfm_memory_validation_level_default, Work, Arg, ReturnAddress);
	}

	Work(Arg);
}

extern "C" autortfm_status autortfm_close(void (*UninstrumentedWork)(void*), void (*InstrumentedWork)(void*), void* Arg)
{
	if (autortfm_is_closed())
	{
		return RTFM_autortfm_close(UninstrumentedWork, InstrumentedWork, Arg);
	}

	autortfm_status Result = autortfm_status_ontrack;

	if (ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		UE_CLOG(!FContext::Get()->IsTransactional(), LogAutoRTFM, Fatal, TEXT("Close called from an outside a transaction."));

		FContext* const Context = FContext::Get();

		if (LIKELY(InstrumentedWork))
		{
			Result = static_cast<autortfm_status>(Context->CallClosedNest(InstrumentedWork, Arg));
		}
		else
		{
			if (ForTheRuntime::GetInternalAbortAction() == ForTheRuntime::EAutoRTFMInternalAbortActionState::Crash)
			{
				UE_LOG(LogAutoRTFM, Fatal, TEXT("Could not find function %p '%s' where '%s'."), UninstrumentedWork, *GetFunctionDescription(UninstrumentedWork), ANSI_TO_TCHAR("autortfm_close"));
			}
			else
			{
				ensureMsgf(!ForTheRuntime::GetEnsureOnInternalAbort(), TEXT("Could not find function %p '%s' where '%s'."), UninstrumentedWork, *GetFunctionDescription(UninstrumentedWork), ANSI_TO_TCHAR("autortfm_close"));
			}
	        Context->AbortByLanguageAndThrow();
		}
	}
	else
	{
		UninstrumentedWork(Arg);
	}

	return Result;
}

extern "C" void autortfm_record_open_write(void* Ptr, size_t Size)
{
	if (autortfm_is_closed())
	{
		return RTFM_autortfm_record_open_write_err(Ptr, Size);
	}
	else if (FContext::Get()->IsTransactional())
	{
		if (FTransaction* CurrentTransaction = FContext::Get()->GetCurrentTransaction())
		{
			CurrentTransaction->RecordWrite(Ptr, Size);
		}
	}
}

extern "C" void autortfm_record_open_write_no_memory_validation(void* Ptr, size_t Size)
{
	if (autortfm_is_closed())
	{
		return RTFM_autortfm_record_open_write_err(Ptr, Size);
	}
	else if (FContext::Get()->IsTransactional())
	{
		if (FTransaction* CurrentTransaction = FContext::Get()->GetCurrentTransaction())
		{
			CurrentTransaction->RecordWrite(Ptr, Size, /* bNoMemoryValidation */ true);
		}
	}
}

extern "C" UE_AUTORTFM_NOAUTORTFM void autortfm_register_open_to_closed_functions(autortfm_open_to_closed_table* Table)
{
	Table->Next = GPendingOpenToClosedRegistrations;
	GPendingOpenToClosedRegistrations = Table;

	if (IsAutoRTFMInitialized())
	{
		ProcessAllPendingOpenToClosedRegistrations();
	}
}

extern "C" bool autortfm_is_on_current_transaction_stack(void* Ptr)
{
	if (!FContext::Get()->IsTransactional())
	{
		return false;
	}
	else if (FTransaction* CurrentTransaction = FContext::Get()->GetCurrentTransaction())
	{
		return CurrentTransaction->IsOnStack(Ptr);
	}
	else
	{
		return false;
	}
}

void ForTheRuntime::Initialize(const ForTheRuntime::FExternAPI& ExternAPI)
{
	autortfm_initialize(&ExternAPI);
}

void ForTheRuntime::CascadingAbortTransactionInternal(TTask<void()>&& RunAfterAbort)
{
	ASSERT(autortfm_is_closed());
	RTFM_CascadingAbortTransactionInternal(MoveTemp(RunAfterAbort));
}

void ForTheRuntime::CascadingRetryTransactionInternal(TTask<void()>&& RunAfterAbortBeforeRetryWork)
{
	if (autortfm_is_closed())
	{
		return RTFM_CascadingRetryTransactionInternal(MoveTemp(RunAfterAbortBeforeRetryWork));
	}
}

void ForTheRuntime::OnCommitInternal(TTask<void()> && Work)
{
	if (autortfm_is_closed())
	{
		return RTFM_OnCommitInternal(MoveTemp(Work));
	}

	Work();
}

void ForTheRuntime::OnAbortInternal(TTask<void()> && Work)
{
	if (autortfm_is_closed())
	{
		return RTFM_OnAbortInternal(MoveTemp(Work));
	}
}

void ForTheRuntime::PushOnCommitHandlerInternal(const void* Key, TTask<void()>&& Work)
{
	if (autortfm_is_closed())
	{
		return RTFM_PushOnCommitHandlerInternal(Key, MoveTemp(Work));
	}
}

void ForTheRuntime::PopOnCommitHandlerInternal(const void* Key)
{
	if (autortfm_is_closed())
	{
		return RTFM_PopOnCommitHandlerInternal(Key);
	}
}

void ForTheRuntime::PopAllOnCommitHandlersInternal(const void* Key)
{
	if (autortfm_is_closed())
	{
		return RTFM_PopAllOnCommitHandlersInternal(Key);
	}
}

void ForTheRuntime::PushOnAbortHandlerInternal(const void* Key, TTask<void()> && Work)
{
	if (autortfm_is_closed())
	{
		return RTFM_PushOnAbortHandlerInternal(Key, MoveTemp(Work));
	}
}

void ForTheRuntime::PopOnAbortHandlerInternal(const void* Key)
{
	if (autortfm_is_closed())
	{
		return RTFM_PopOnAbortHandlerInternal(Key);
	}
}

void ForTheRuntime::PopAllOnAbortHandlersInternal(const void* Key)
{
	if (autortfm_is_closed())
	{
		return RTFM_PopAllOnAbortHandlersInternal(Key);
	}
}

extern "C" void autortfm_on_commit(void (*Work)(void*), void* Arg)
{
	if (autortfm_is_closed())
	{
		return RTFM_autortfm_on_commit(Work, Arg);
	}

    Work(Arg);
}

extern "C" void autortfm_on_abort(void (*Work)(void*), void* Arg)
{
	if (autortfm_is_closed())
	{
		return RTFM_autortfm_on_abort(Work, Arg);
	}

}

extern "C" void autortfm_push_on_abort_handler(const void* Key, void (*Work)(void*), void* Arg)
{
	if (autortfm_is_closed())
	{
		return RTFM_autortfm_push_on_abort_handler(Key, Work, Arg);
	}

}

extern "C" void autortfm_pop_on_abort_handler(const void* Key)
{
	if (autortfm_is_closed())
	{
		return RTFM_autortfm_pop_on_abort_handler(Key);
	}

}

extern "C" void* autortfm_did_allocate(void* Ptr, size_t Size)
{
	if (autortfm_is_closed())
	{
		return RTFM_autortfm_did_allocate(Ptr, Size);
	}

    return Ptr;
}

extern "C" void autortfm_did_free(void* Ptr)
{
	if (autortfm_is_closed())
	{
		return RTFM_autortfm_did_free(Ptr);
	}

	// We only need to process did free if we need to track allocation locations.
	if constexpr (bTrackAllocationLocations)
	{
		if (UNLIKELY(GIsCriticalError))
		{
			return;
		}

		if (FContext* Context = FContext::Get(); Context && Context->IsTransactional())
		{
			// We only care about frees that are occurring when the transaction
			// is in an on-going state (it's not committing or aborting).
			if (EContextStatus::OnTrack == Context->GetStatus())
			{
				Context->DidFree(Ptr);
			}
		}
	}
}

// If running with AutoRTFM enabled, then perform an ABI check between the
// AutoRTFM compiler and the AutoRTFM runtime, to ensure that memory is being
// laid out in an identical manner between the AutoRTFM runtime and the AutoRTFM
// compiler pass. Should not be called manually by the user, a call to this will
// be injected by the compiler into a global constructor in the AutoRTFM compiled
// code.
extern "C" UE_AUTORTFM_NOAUTORTFM void autortfm_check_abi(void* const Ptr, const size_t Size)
{
    struct FConstants final
    {
		const uint32_t Major = AutoRTFM::Constants::Major;
		const uint32_t Minor = AutoRTFM::Constants::Minor;
		const uint32_t Patch = AutoRTFM::Constants::Patch;

		// This is messy - but we want to do comparisons but without comparing any padding bytes.
		// Before C++20 we cannot use a default created operator== and operator!=, so we use this
		// ugly trick to just compare the members.
	private:
		auto Tied() const
		{
			return Tie(Major, Minor, Patch);
		}

	public:
		bool operator==(const FConstants& Other) const
		{
			return Tied() == Other.Tied();
		}

		bool operator!=(const FConstants& Other) const
		{
			return !(*this == Other);
		}
    } RuntimeConstants;

	UE_CLOG(sizeof(FConstants) != Size, LogAutoRTFM, Fatal, TEXT("ABI error between AutoRTFM compiler and runtime."));

    const FConstants* const CompilerConstants = static_cast<FConstants*>(Ptr);

	UE_CLOG(RuntimeConstants != *CompilerConstants, LogAutoRTFM, Fatal, TEXT("ABI error between AutoRTFM compiler and runtime."));
}
} // namespace AutoRTFM

#endif // defined(__AUTORTFM) && __AUTORTFM
