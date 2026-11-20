// Copyright Epic Games, Inc. All Rights Reserved.

#include "VersePredictsContext.h"

#if WITH_VERSE_BPVM
#include "HAL/PlatformTime.h"
#include "UObject/Script.h"
#include "UObject/ScriptTimeLimiter.h"
#include "VerseNativeCVars.h"
#include "VerseVM/VVMContentScope.h"
#include "VerseVM/VVMVerseHangDetection.h"
#endif

namespace verse
{

FVersePredictsNode& GetTLSPredictsClientContextNodeID()
{
	thread_local FVersePredictsNode TLSPredictsClientContextNodeID;
	return TLSPredictsClientContextNodeID;
}

static int32& GetTLSServerPredictsContextDepth()
{
	thread_local int32 TLSServerPredictsContextDepth = 0;
	return TLSServerPredictsContextDepth;
}

bool IsInServerPredictsContext()
{
	return GetTLSServerPredictsContextDepth() > 0;
}

FScopedServerPredictsContext::FScopedServerPredictsContext(bool bEnter)
	: bEntered(bEnter)
{
	if (bEntered)
	{
		++GetTLSServerPredictsContextDepth();
	}
}

FScopedServerPredictsContext::~FScopedServerPredictsContext()
{
	if (bEntered)
	{
		--GetTLSServerPredictsContextDepth();
	}
}

TDelegate<bool(const UObject*)> FPredictsContextDelegates::IsRunnable;
TDelegate<double(FVersePredictsNode)> FPredictsContextDelegates::GetClientExecutionTimeRemaining;
TDelegate<void(FVersePredictsNode, double)> FPredictsContextDelegates::EndClientExecution;
TDelegate<bool(const UWorld*)> FPredictsContextDelegates::IsClientCircuitBreakerTripped;
TMulticastDelegate<void(const UWorld*)> FPredictsContextDelegates::OnClientCircuitBreakerChanged;
TDelegate<bool(const UWorld*, FClientCircuitBreakerState&)> FPredictsContextDelegates::GetClientCircuitBreakerState;
TMulticastDelegate<void()> FPredictsContextDelegates::OnTopLevelPredictsContextExited;

FScopedClientPredictsContext::FBudgetSave FScopedClientPredictsContext::ApplyBudget(double RemainingBudgetSeconds)
{
#if WITH_VERSE_BPVM
	FBudgetSave Saved;
	Saved.StartingTime = FPlatformTime::Seconds();
	Saved.TotalOverheadTime = 0.0;
	UE::FScriptTimeLimiter::Get().SwapTimerState(Saved.StartingTime, Saved.TotalOverheadTime);

	Saved.HangDetectionThresholdSeconds = static_cast<float>(RemainingBudgetSeconds);
	VerseHangDetection::SwapVerseHangThreshold(Saved.HangDetectionThresholdSeconds);

	Saved.MaxLoopIterations = Verse::CVarPredictsClientCallMaxLoopIterations.GetValueOnAnyThread();
	FBlueprintCoreDelegates::SwapScriptMaximumLoopIterations(Saved.MaxLoopIterations);

	Saved.bRaiseRuntimeErrorOnExecutionTimeLimit = false;
	FContentScopeGuard::SwapRaiseRuntimeErrorOnExecutionTimeLimit(Saved.bRaiseRuntimeErrorOnExecutionTimeLimit);

#if DO_BLUEPRINT_GUARD
	FBlueprintContextTracker::Get().ResetRunaway();
#endif

	return Saved;
#else
	unimplemented();
	return {};
#endif
}

double FScopedClientPredictsContext::RestoreBudget(FBudgetSave& Saved)
{
#if WITH_VERSE_BPVM
	const double EndTime = FPlatformTime::Seconds();
	UE::FScriptTimeLimiter::Get().SwapTimerState(Saved.StartingTime, Saved.TotalOverheadTime);
	VerseHangDetection::SwapVerseHangThreshold(Saved.HangDetectionThresholdSeconds);
	FBlueprintCoreDelegates::SwapScriptMaximumLoopIterations(Saved.MaxLoopIterations);
	FContentScopeGuard::SwapRaiseRuntimeErrorOnExecutionTimeLimit(Saved.bRaiseRuntimeErrorOnExecutionTimeLimit);

	const double OverheadTime = VerseHangDetection::ShouldExcludeOverhead() ? Saved.TotalOverheadTime : 0.0;
	return EndTime - Saved.StartingTime - OverheadTime;
#else
	unimplemented();
	return 0.0;
#endif
}

FScopedClientPredictsContext::FScopedClientPredictsContext(FVersePredictsNode Node, FContentScopeGuard&)
{
	if (!Node.IsClient())
	{
		return;
	}

	PreviousPredictsClientNodeID = verse::GetTLSPredictsClientContextNodeID();
	if (PreviousPredictsClientNodeID.IsClient())
	{
		ensure(PreviousPredictsClientNodeID == Node);
		return;
	}

	const double RemainingBudgetSeconds = FPredictsContextDelegates::GetClientExecutionTimeRemaining.IsBound()
		? FPredictsContextDelegates::GetClientExecutionTimeRemaining.Execute(Node)
		: 0.0;
	if (RemainingBudgetSeconds <= 0.0)
	{
		bCanExecute = false;
		return;
	}

	verse::GetTLSPredictsClientContextNodeID() = Node;
	BudgetSave = ApplyBudget(RemainingBudgetSeconds);
	bEnteredTopLevel = true;
}

FScopedClientPredictsContext::~FScopedClientPredictsContext()
{
	if (!bEnteredTopLevel)
	{
		return;
	}

	const double ElapsedExecutionSeconds = RestoreBudget(BudgetSave);
	FPredictsContextDelegates::EndClientExecution.ExecuteIfBound(verse::GetTLSPredictsClientContextNodeID(), ElapsedExecutionSeconds);
	verse::GetTLSPredictsClientContextNodeID() = PreviousPredictsClientNodeID;
	FPredictsContextDelegates::OnTopLevelPredictsContextExited.Broadcast();
}

} // namespace verse
