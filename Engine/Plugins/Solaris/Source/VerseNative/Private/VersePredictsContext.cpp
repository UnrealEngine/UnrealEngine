// Copyright Epic Games, Inc. All Rights Reserved.

#include "VersePredictsContext.h"

#if WITH_VERSE_BPVM
#include "HAL/PlatformTime.h"
#include "UObject/Script.h"
#include "UObject/ScriptTimeLimiter.h"
#include "VerseNativeCVars.h"
#include "VerseVM/VVMVerseHangDetection.h"
#endif

namespace verse
{

FVersePredictsNode& GetTLSPredictsClientContextNodeID()
{
	thread_local FVersePredictsNode TLSPredictsClientContextNodeID;
	return TLSPredictsClientContextNodeID;
}

TDelegate<bool(const UObject*)> FPredictsContextDelegates::IsRunnable;
TMulticastDelegate<void()> FPredictsContextDelegates::OnTopLevelPredictsContextExited;

FScopedClientPredictsContext::FBudgetSave FScopedClientPredictsContext::ApplyBudget()
{
#if WITH_VERSE_BPVM
	FBudgetSave Saved;
	Saved.StartingTime = FPlatformTime::Seconds();
	Saved.TotalOverheadTime = 0.0;
	UE::FScriptTimeLimiter::Get().SwapTimerState(Saved.StartingTime, Saved.TotalOverheadTime);

	Saved.HangDetectionThresholdSeconds = Verse::CVarPredictsClientCallTimeoutSeconds.GetValueOnAnyThread();
	VerseHangDetection::SwapVerseHangThreshold(Saved.HangDetectionThresholdSeconds);

	Saved.MaxLoopIterations = Verse::CVarPredictsClientCallMaxLoopIterations.GetValueOnAnyThread();
	FBlueprintCoreDelegates::SwapScriptMaximumLoopIterations(Saved.MaxLoopIterations);

#if DO_BLUEPRINT_GUARD
	FBlueprintContextTracker::Get().ResetRunaway();
#endif

	return Saved;
#else
	unimplemented();
	return {};
#endif
}

void FScopedClientPredictsContext::RestoreBudget(FBudgetSave& Saved)
{
#if WITH_VERSE_BPVM
	UE::FScriptTimeLimiter::Get().SwapTimerState(Saved.StartingTime, Saved.TotalOverheadTime);
	VerseHangDetection::SwapVerseHangThreshold(Saved.HangDetectionThresholdSeconds);
	FBlueprintCoreDelegates::SwapScriptMaximumLoopIterations(Saved.MaxLoopIterations);
#else
	unimplemented();
#endif
}

FScopedClientPredictsContext::FScopedClientPredictsContext(FVersePredictsNode Node)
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

	verse::GetTLSPredictsClientContextNodeID() = Node;
	BudgetSave = ApplyBudget();
	bEnteredTopLevel = true;
}

FScopedClientPredictsContext::~FScopedClientPredictsContext()
{
	if (!bEnteredTopLevel)
	{
		return;
	}

	RestoreBudget(BudgetSave);
	verse::GetTLSPredictsClientContextNodeID() = PreviousPredictsClientNodeID;
	FPredictsContextDelegates::OnTopLevelPredictsContextExited.Broadcast();
}

} // namespace verse
