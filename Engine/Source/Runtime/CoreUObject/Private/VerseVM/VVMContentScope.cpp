// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "VerseVM/VVMContentScope.h"
#include "Blueprint/BlueprintExceptionInfo.h"
#include "Internationalization/Internationalization.h"
#include "Logging/LogMacros.h"
#include "Misc/StringBuilder.h"
#include "UObject/Package.h"
#include "UObject/Script.h"
#include "UObject/ScriptTimeLimiter.h"
#include "UObject/Stack.h"
#include "VerseVM/VVMInstantiationContext.h"
#include "VerseVM/VVMRuntimeError.h"
#include "VerseVM/VVMVerseHangDetection.h"

DEFINE_LOG_CATEGORY(LogContentScope);

namespace verse
{
void FContentScope::SetCreatorDebugName(const FStringView& InCreatorDebugName)
{
	TStringBuilder<64> Builder;
	Builder.Append(InCreatorDebugName);
	Builder.Append(TEXT("_VerseContentScope"));
	CreatorDebugName = FString(Builder);
}

void FContentScope::SetCreatorDebugNameFromObject(const UObject* Object)
{
	if (Object)
	{
		SetCreatorDebugName(Object->GetName());
	}
	else
	{
		CreatorDebugName = TEXT("FContentScope");
	}
}

FString FContentScope::GetCreatorDebugName() const
{
	return CreatorDebugName;
}

FContentScopeGuard::FContentScopeGuard(const TSharedRef<FContentScope>& Scope)
	: ContentScope(Scope)
{
	ensure(Scope->ShouldExecuteCodeWithThisScope());

	FContentScopeGuard*& ActiveScopeGuard = GetActiveScopeGuard();
	Parent = ActiveScopeGuard;
	ActiveScopeGuard = this;

	UE::FScriptTimeLimiter::Get().StartTimer();

	UE_LOGF(LogContentScope, Verbose, "ContentScope: EnterGuard [%p] with parent [%p] for Scope [%p]: [%ls]", this, Parent, &Scope.Get(), *Scope->GetCreatorDebugName());
}

FContentScopeGuard::~FContentScopeGuard()
{
	FContentScopeGuard*& ActiveScopeGuard = GetActiveScopeGuard();
	if (!ensure(this == ActiveScopeGuard))
	{
		return;
	}

	UE_LOGF(LogContentScope, Verbose, "ContentScope: ExitGuard [%p] with parent [%p] for Scope [%p]: [%ls]", this, Parent, &ContentScope.Get(), *ContentScope->GetCreatorDebugName());

	EnforceExecutionTime();

	ActiveScopeGuard = Parent;
	if (Parent == nullptr)
	{
		for (TFunction<void()>& PendingOnInactiveCallback : PendingOnInactiveCallbacks)
		{
			PendingOnInactiveCallback();
		}
		PendingOnInactiveCallbacks.Empty();
	}

	UE::FScriptTimeLimiter::Get().StopTimer();

	ensure(PendingOnInactiveCallbacks.Num() == 0);
}

void FContentScopeGuard::ScheduleTerminateContentScope(TSharedRef<FContentScope> ContentScope)
{
	OnInactive([ContentScope] {
		ContentScope->Terminate();
	});
}

void FContentScopeGuard::OnInactive(TFunction<void()>&& Callback)
{
	if (FContentScopeGuard* RootGuard = GetRootScopeGuard())
	{
		RootGuard->PendingOnInactiveCallbacks.Add(MoveTemp(Callback));
	}
	else
	{
		Callback();
	}
}

static bool& GetTLSRaiseRuntimeErrorOnExecutionTimeLimit()
{
	thread_local bool bRaiseRuntimeErrorOnExecutionTimeLimit = true;
	return bRaiseRuntimeErrorOnExecutionTimeLimit;
}

bool FContentScopeGuard::EnforceExecutionTimeForActiveContentScope()
{
	if (FContentScopeGuard* ActiveScopeGuard = GetActiveScopeGuard())
	{
		return ActiveScopeGuard->EnforceExecutionTime();
	}
	return true;
}

void FContentScopeGuard::SwapRaiseRuntimeErrorOnExecutionTimeLimit(bool& InOutRaiseRuntimeErrorOnExecutionTimeLimit)
{
	Swap(GetTLSRaiseRuntimeErrorOnExecutionTimeLimit(), InOutRaiseRuntimeErrorOnExecutionTimeLimit);
}

FContentScopeGuard*& FContentScopeGuard::GetActiveScopeGuard()
{
	thread_local FContentScopeGuard* ActiveScopeGuard = nullptr;
	return ActiveScopeGuard;
}

FContentScopeGuard* FContentScopeGuard::GetRootScopeGuard()
{
	FContentScopeGuard* Guard = nullptr;
	for (FContentScopeGuard* Current = GetActiveScopeGuard(); Current; Current = Current->Parent)
	{
		Guard = Current;
	}
	return Guard;
}

bool FContentScopeGuard::EnforceExecutionTime()
{
#if WITH_VERSE_BPVM
	if (const FFrame* Frame = FFrame::GetThreadLocalTopStackFrame(); Frame && Frame->bAbortingExecution)
	{
		return false;
	}

	// If we already have terminated the current content scope, don't bother checking further or raising new errors.
	if (!ContentScope->WasTerminated() && UE::FScriptTimeLimiter::Get().HasExceededTimeLimit())
	{
		if (!GetTLSRaiseRuntimeErrorOnExecutionTimeLimit())
		{
			if (FFrame* Frame = FFrame::GetThreadLocalTopStackFrame())
			{
				FBlueprintExceptionInfo TimeoutExceptionInfo(
					EBlueprintExceptionType::InfiniteLoop,
					NSLOCTEXT("ScriptCore", "TimedOut", "Computation timed out - see log for stack trace"));
				FBlueprintCoreDelegates::ThrowScriptException(Frame->Object, *Frame, TimeoutExceptionInfo);
			}
			return false;
		}

		RAISE_VERSE_RUNTIME_ERROR_FORMAT(
			Verse::ERuntimeDiagnostic::ErrRuntime_ComputationLimitExceeded,
			TEXT("Script (%s) has exceeded its maximum running time. Possible infinite loop or excessive computation."),
			*ContentScope->GetCreatorDebugName());
		return false;
	}
#endif
	return true;
}

UObject* GetInstantiationOuter()
{
	UObject* Outer = Verse::FInstantiationScope::Get().Outer;
	if (!Outer && FContentScopeGuard::IsActive())
	{
		Outer = const_cast<UObject*>(FContentScopeGuard::GetActiveScope()->GetInstantiationOuter());
	}
	if (!Outer)
	{
		Outer = GetTransientPackage();
	}
	return Outer;
}

EObjectFlags GetInstantiationFlags()
{
	return Verse::FInstantiationScope::Get().Flags;
}
} // namespace verse