// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTestCVarState.h"

#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "Misc/AutomationTest.h"
#include "Misc/CString.h"
#include "Misc/StringBuilder.h"
#include "Misc/StringFormatArg.h"

DEFINE_LOG_CATEGORY(LogSharedCVarState);

FSharedCVarTestState::FSharedCVarTestState(EConsoleVariableFlags InSetBy)
	: SetBy(InSetBy)
{
}

FSharedCVarTestState::~FSharedCVarTestState()
{
	// A module-static instance dies when its test module unloads (e.g. plugin recompile) while the
	// Core-resident framework lives on: the raw-pointer registrations must be removed or the next
	// OnTestStartEvent broadcast dereferences freed memory. Skipped during process exit, where the
	// framework singleton's destruction order relative to this instance is unspecified and nothing
	// broadcasts anymore.
	if (!IsEngineExitRequested())
	{
		if (bActive)
		{
			RestoreAmbient();
		}
		if (TestStartHandle.IsValid())
		{
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			Framework.OnTestStartEvent.Remove(TestStartHandle);
			Framework.OnAfterAllTestsEvent.Remove(AfterAllTestsHandle);
		}
	}
}

void FSharedCVarTestState::Reconcile(FAutomationTestBase& InOwningTest, TConstArrayView<FDesiredValue> InForcedValues)
{
	if (!bActive && InForcedValues.IsEmpty())
	{
		// Nothing overridden and nothing to override: stay dormant.
		return;
	}

	OwningTests.Add(&InOwningTest);

	// Force the named values, snapshotting each CVar's pre-override value and priority tier on
	// first touch (before anything is written).
	for (const FDesiredValue& Desired : InForcedValues)
	{
		FTrackedCVar* Tracked = FindOrAddTracked(Desired.Name);
		if (!Tracked->CVar)
		{
			InOwningTest.AddError(FString::Format(
				TEXT("Could not find CVar {0} — the test will not run with the intended CVar state."), {Desired.Name}));
			continue;
		}

		if (!Tracked->bEverForced)
		{
			EnsureFrameworkHooks();
			bActive = true;
			Tracked->bAmbientValue = Tracked->CVar->GetBool();
			Tracked->AmbientSetBy = (EConsoleVariableFlags)(Tracked->CVar->GetFlags() & ECVF_SetByMask);
			Tracked->bEverForced = true;
		}

		if (Tracked->CVar->GetBool() != Desired.bValue)
		{
			UE_LOGF(LogSharedCVarState, Verbose, "Reconcile (%ls): %ls %ls -> %ls",
				*InOwningTest.GetBeautifiedTestName(), Tracked->Name,
				Tracked->CVar->GetBool() ? TEXT("true") : TEXT("false"), Desired.bValue ? TEXT("true") : TEXT("false"));
			Tracked->CVar->Set(Desired.bValue, SetBy);
			Tracked->bTierWritten = true;
		}
	}

	// Every CVar previously forced but not named in this call is restored to its pre-override
	// value and priority.
	for (FTrackedCVar& Tracked : TrackedCVars)
	{
		if (!Tracked.bEverForced || !Tracked.CVar)
		{
			continue;
		}

		bool bForcedThisCall = false;
		for (const FDesiredValue& Desired : InForcedValues)
		{
			if (FCString::Stricmp(Tracked.Name, Desired.Name) == 0)
			{
				bForcedThisCall = true;
				break;
			}
		}

		if (!bForcedThisCall)
		{
			RestoreTracked(Tracked, &InOwningTest);
			// Drop segment membership so a later re-force takes a fresh pre-override snapshot:
			// another same-tier writer may have changed the ambient in the meantime.
			Tracked.bEverForced = false;
		}
	}

	// Read the values back from the console manager so the line is evidence of the state the
	// test actually runs with, not of what was requested.
	if (UE_LOG_ACTIVE(LogSharedCVarState, VeryVerbose))
	{
		TStringBuilder<256> State;
		bool bFirst = true;
		for (const FTrackedCVar& Tracked : TrackedCVars)
		{
			if (!Tracked.bEverForced)
			{
				continue;
			}
			State.Appendf(TEXT("%s%s=%s"), bFirst ? TEXT("") : TEXT(" "), Tracked.Name,
				!Tracked.CVar ? TEXT("<missing>") : Tracked.CVar->GetBool() ? TEXT("true") : TEXT("false"));
			bFirst = false;
		}
		UE_LOGF(LogSharedCVarState, VeryVerbose, "Reconcile (%ls): effective state: %ls",
			*InOwningTest.GetBeautifiedTestName(), State.ToString());
	}
}

void FSharedCVarTestState::ReconcileToAmbient(FAutomationTestBase& InOwningTest)
{
	Reconcile(InOwningTest, {});
}

IConsoleVariable* FSharedCVarTestState::GetCVar(const TCHAR* InName)
{
	return FindOrAddTracked(InName)->CVar;
}

FSharedCVarTestState::FTrackedCVar* FSharedCVarTestState::FindOrAddTracked(const TCHAR* InName)
{
	for (FTrackedCVar& Tracked : TrackedCVars)
	{
		if (FCString::Stricmp(Tracked.Name, InName) == 0)
		{
			if (!Tracked.CVar)
			{
				// Untracked lookup: a name that stays unresolved is retried on every call, and the
				// console manager's FindConsoleObject() frequency warning is the very thing the
				// cached-pointer design exists to avoid.
				Tracked.CVar = IConsoleManager::Get().FindConsoleVariable(InName, /*bTrackFrequentCalls=*/false);
			}
			return &Tracked;
		}
	}

	FTrackedCVar& Tracked = TrackedCVars.AddDefaulted_GetRef();
	Tracked.Name = InName;
	Tracked.CVar = IConsoleManager::Get().FindConsoleVariable(InName, /*bTrackFrequentCalls=*/false);
	return &Tracked;
}

void FSharedCVarTestState::EnsureFrameworkHooks()
{
	if (!TestStartHandle.IsValid())
	{
		FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
		TestStartHandle = Framework.OnTestStartEvent.AddRaw(this, &FSharedCVarTestState::HandleTestStarting);
		AfterAllTestsHandle = Framework.OnAfterAllTestsEvent.AddRaw(this, &FSharedCVarTestState::HandleAllTestsComplete);
	}
}

void FSharedCVarTestState::HandleTestStarting(FAutomationTestBase* StartingTest)
{
	if (bActive && !OwningTests.Contains(StartingTest))
	{
		UE_LOGF(LogSharedCVarState, Verbose, "Restoring ambient CVar values: test outside this family is starting (%ls)",
			StartingTest ? *StartingTest->GetBeautifiedTestName() : TEXT("<null>"));
		RestoreAmbient();
	}
}

void FSharedCVarTestState::HandleAllTestsComplete()
{
	if (bActive)
	{
		UE_LOGF(LogSharedCVarState, Verbose, "Restoring ambient CVar values: test session ended");
		RestoreAmbient();
	}
}

void FSharedCVarTestState::RestoreAmbient()
{
	for (FTrackedCVar& Tracked : TrackedCVars)
	{
		if (!Tracked.bEverForced)
		{
			continue;
		}

		RestoreTracked(Tracked, nullptr);

		// Cleared so a later Reconcile re-snapshots the entry; the resolved pointer stays cached.
		Tracked.bEverForced = false;
	}

	// The owning-spec set scopes one session segment; a later Reconcile re-registers its caller.
	OwningTests.Reset();
	bActive = false;
}

void FSharedCVarTestState::RestoreTracked(FTrackedCVar& Tracked, FAutomationTestBase* InOwningTest)
{
	if (!Tracked.CVar || !Tracked.bTierWritten)
	{
		// This instance never wrote the CVar: the console state was never disturbed, and unsetting
		// the tier here could discard an entry some other writer owns at the same tier.
		return;
	}

	const bool bBefore = Tracked.CVar->GetBool();

	// Unset (rather than Set) so the CVar's value AND SetBy priority fall back through the
	// console-variable history: writing the old value back at this instance's own priority would
	// pin the CVar at that priority for the rest of the process, silently locking out every
	// lower-priority writer (config, scalability, hotfix, plain code sets). When the pre-override
	// value itself lived at this same tier, the forcing Set replaced it in the tier's single
	// history slot, so re-establish the snapshot on top of the fallback.
	Tracked.CVar->Unset(SetBy);
	if (Tracked.AmbientSetBy == (EConsoleVariableFlags)((uint32)SetBy & ECVF_SetByMask))
	{
		Tracked.CVar->Set(Tracked.bAmbientValue, SetBy);
	}

	Tracked.bTierWritten = false;

	const bool bAfter = Tracked.CVar->GetBool();
	if (bBefore != bAfter)
	{
		if (InOwningTest)
		{
			UE_LOGF(LogSharedCVarState, Verbose, "Reconcile (%ls): %ls %ls -> %ls",
				*InOwningTest->GetBeautifiedTestName(), Tracked.Name,
				bBefore ? TEXT("true") : TEXT("false"), bAfter ? TEXT("true") : TEXT("false"));
		}
		else
		{
			UE_LOGF(LogSharedCVarState, Verbose, "RestoreAmbient: %ls %ls -> %ls",
				Tracked.Name, bBefore ? TEXT("true") : TEXT("false"), bAfter ? TEXT("true") : TEXT("false"));
		}
	}
}
