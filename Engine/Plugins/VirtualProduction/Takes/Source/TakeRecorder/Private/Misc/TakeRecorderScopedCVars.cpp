// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/TakeRecorderScopedCVars.h"

#include "HAL/IConsoleManager.h"
#include "Logging/LogMacros.h"
#include "TakesCoreLog.h"

namespace UE::TakeRecorder
{

/** Tags the ECVF_SetByTemp entry a recording adds to a console variable, so that releasing it leaves any other entry in place. */
static const FName RecordScopedCVarTag("TakeRecorder");

bool FScopedCVars::Apply(FName InCVarName, const FString& InValue)
{
	if (Guards.Contains(InCVarName))
	{
		return false;
	}

	const FString CVarName = InCVarName.ToString();
	const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*CVarName);
	if (CVar == nullptr || !CVar->IsEnabled())
	{
		UE_LOGF(LogTakesCore, Warning, "Skipping %ls as it does not resolve to a valid enabled console variable.", *CVarName);
		return false;
	}

	const uint32 CurrentSetBy = CVar->GetFlags() & ECVF_SetByMask;
	if (CurrentSetBy > ECVF_SetByTemp)
	{
		UE_LOGF(LogTakesCore, Warning, "Skipping %ls as it is already set at %ls, a higher priority than a recording can override.",
			*CVarName, GetConsoleVariableSetByName(static_cast<EConsoleVariableFlags>(CurrentSetBy)));
		return false;
	}

	const FString CVarValue = CVar->GetString();
	if (CVarValue.Equals(InValue, ESearchCase::CaseSensitive))
	{
		UE_LOGF(LogTakesCore, Verbose, "Not applying %ls to %ls as it is already set to this value.", *InValue, *CVarName);
		return false;
	}

	Guards.Emplace(InCVarName, MakeUnique<FScopedStringCVar>(CVarName, *InValue, RecordScopedCVarTag));

	return true;
}

bool FScopedCVars::Release(FName InCVarName)
{
	return Guards.Remove(InCVarName) > 0;
}

} // namespace UE::TakeRecorder
