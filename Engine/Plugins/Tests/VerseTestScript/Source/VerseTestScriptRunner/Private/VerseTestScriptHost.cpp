// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTestScriptHost.h"

#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Templates/UnrealTemplate.h"
#include "VerseTestScriptCore.h"

namespace UE::VerseTestScript
{
size_t RunHosted(TArray<FString> Args)
{
	Args.Insert(TEXT("VerseTestScript"), 0);
	TArray<TCHAR*> ArgV;
	for (FString& Arg : Args)
	{
		ArgV.Add(const_cast<TCHAR*>(*Arg));
	}

	FOptions Options;
	Options.GetDefaultTestsPath = []
	{
		return FPaths::ConvertRelativePathToFull(FPaths::EngineSourceDir() / TEXT("Programs/VerseTestScriptCmd/Tests"));
	};
	Options.bUseAllHostPackages = true;

	struct FSavedConsoleVariable
	{
		FString Value;
		EConsoleVariableFlags SetBy;
	};
	TMap<FString, FSavedConsoleVariable> SavedConsoleVariables;
	IConsoleManager::Get().ForEachConsoleObjectThatStartsWith(
		FConsoleObjectVisitor::CreateLambda([&SavedConsoleVariables](const TCHAR* Name, IConsoleObject* Object) {
			if (IConsoleVariable* Variable = Object->AsVariable())
			{
				SavedConsoleVariables.Add(Name, {Variable->GetString(), EConsoleVariableFlags(Variable->GetFlags() & ECVF_SetByMask)});
			}
		}),
		TEXT(""));
	const AutoRTFM::ForTheRuntime::EAutoRTFMEnabledState SavedEnabledState = AutoRTFM::Testing::ForceSetAutoRTFMRuntime(AutoRTFM::ForTheRuntime::AutoRTFM_Enabled);
	AutoRTFM::Testing::ForceSetAutoRTFMRuntime(SavedEnabledState);
	const bool bWasEnsureOnInternalAbort = AutoRTFM::ForTheRuntime::GetEnsureOnInternalAbort();
	const AutoRTFM::ForTheRuntime::EAutoRTFMInternalAbortActionState SavedInternalAbortAction = AutoRTFM::ForTheRuntime::GetInternalAbortAction();
	const AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState SavedRetryTransaction = AutoRTFM::ForTheRuntime::GetRetryTransaction();
	ON_SCOPE_EXIT
	{
		for (const TPair<FString, FSavedConsoleVariable>& Saved : SavedConsoleVariables)
		{
			IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(*Saved.Key, false);
			if (!Variable)
			{
				continue;
			}
			const EConsoleVariableFlags SetBy = EConsoleVariableFlags(Variable->GetFlags() & ECVF_SetByMask);
			if (Variable->GetString() != Saved.Value.Value)
			{
				Variable->Set(*Saved.Value.Value, SetBy);
			}
			if (SetBy != Saved.Value.SetBy)
			{
				Variable->SetFlags(EConsoleVariableFlags((Variable->GetFlags() & ~ECVF_SetByMask) | Saved.Value.SetBy));
			}
		}
		AutoRTFM::Testing::ForceSetAutoRTFMRuntime(SavedEnabledState);
		AutoRTFM::ForTheRuntime::SetEnsureOnInternalAbort(bWasEnsureOnInternalAbort);
		AutoRTFM::ForTheRuntime::SetInternalAbortAction(SavedInternalAbortAction);
		AutoRTFM::ForTheRuntime::SetRetryTransaction(SavedRetryTransaction);
	};

	const int32 NumEnsuresBefore = FDebug::GetNumEnsureFailures();
	size_t NumErrors = 0;
	{
		TGuardValue<bool> AutomationTestingGuard(GIsAutomationTesting, true);
		NumErrors = Run(ArgV.Num(), ArgV.GetData(), Options);
	}
	return NumErrors + static_cast<size_t>(FDebug::GetNumEnsureFailures() - NumEnsuresBefore);
}
}
