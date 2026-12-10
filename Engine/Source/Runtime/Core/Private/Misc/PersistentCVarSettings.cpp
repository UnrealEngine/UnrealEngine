// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/PersistentCVarSettings.h"

#if !UE_BUILD_SHIPPING

#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"
#include "Misc/ConfigCacheIni.h"
#include "Templates/UnrealTemplate.h"

namespace UE
{

/** Resolves a managed cvar from its name, or null if it is no longer registered. */
static IConsoleVariable* FindManagedCVar(const FString& Name)
{
	IConsoleObject* Object = IConsoleManager::Get().FindConsoleObject(*Name, false);
	return Object != nullptr ? Object->AsVariable() : nullptr;
}

FPersistentCVarSettings::FPersistentCVarSettings(
	const TCHAR* InSettingsSection,
	TConstArrayView<const TCHAR*> InCVarNames,
	const TCHAR* InResetCommandName,
	const TCHAR* InResetCommandHelp)
	: SettingsSection(InSettingsSection)
{
	for (const TCHAR* Name : InCVarNames)
	{
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
		if (Variable == nullptr)
		{
			UE_LOGF(LogCore, Warning, "FPersistentCVarSettings ('%ls') could not resolve the cvar '%ls' so it will not be persisted.", *SettingsSection, Name);
			continue;
		}

		// Add to the cvar's multicast OnChanged delegate rather than SetOnChangedCallback the
		// callback only supports one listener at a time and we do not want to block game code from using it.
		const int32 ManagedIndex = ManagedCVars.Num();
		const FDelegateHandle OnChangedHandle = Variable->OnChangedDelegate().AddLambda(
			[this, ManagedIndex](IConsoleVariable* CVar)
			{
				OnCVarChanged(CVar, ManagedIndex);
			});

		ManagedCVars.Add(FManagedCVar{ Name, OnChangedHandle });
	}

	Load();

	if (InResetCommandName != nullptr)
	{
		ResetCommand = MakeUnique<FAutoConsoleCommand>(
			InResetCommandName,
			InResetCommandHelp != nullptr ? InResetCommandHelp : TEXT(""),
			FConsoleCommandDelegate::CreateRaw(this, &FPersistentCVarSettings::ResetToDefault));
	}
}

FPersistentCVarSettings::~FPersistentCVarSettings()
{
	for (const FManagedCVar& Managed : ManagedCVars)
	{
		if (IConsoleVariable* Variable = FindManagedCVar(Managed.Name))
		{
			Variable->OnChangedDelegate().Remove(Managed.OnChangedHandle);
		}
	}
}

void FPersistentCVarSettings::PersistCVar(const FManagedCVar& Managed, IConsoleVariable& CVar)
{
	if (GConfig == nullptr)
	{
		return;
	}

	GConfig->SetString(*SettingsSection, *Managed.Name, *CVar.GetString(), GGameUserSettingsIni);
	GConfig->Flush(false, GGameUserSettingsIni);
}

void FPersistentCVarSettings::OnCVarChanged(IConsoleVariable* CVar, int32 ManagedIndex)
{
	// The callback runs synchronously inside the setter, so setting a managed cvar off the game thread would race
	// bSuppressPersistence and write the config from that thread.
	check(IsInGameThread());

	if (bSuppressPersistence)
	{
		return;
	}

	// We only want to persist edits made through the console (SetByConsole)
	const EConsoleVariableFlags SetBy = EConsoleVariableFlags(CVar->GetFlags() & ECVF_SetByMask);
	if (SetBy != ECVF_SetByConsole)
	{
		return;
	}

	PersistCVar(ManagedCVars[ManagedIndex], *CVar);
}

void FPersistentCVarSettings::Load()
{
	if (GConfig == nullptr)
	{
		return;
	}

	// Apply the saved values below command line priority so that they can be overridden
	TGuardValue<bool> SuppressGuard(bSuppressPersistence, true);
	for (const FManagedCVar& Managed : ManagedCVars)
	{
		FString SavedValue;
		if (!GConfig->GetString(*SettingsSection, *Managed.Name, SavedValue, GGameUserSettingsIni))
		{
			continue;
		}

		if (IConsoleVariable* Variable = FindManagedCVar(Managed.Name))
		{
			Variable->Set(*SavedValue, ECVF_SetByConsoleVariablesIni);
		}
	}
}

void FPersistentCVarSettings::ResetToDefault()
{
	check(IsInGameThread());

	// The guard on bSuppressPersistence prevents us from saving the reset which would defeat the point.
	TGuardValue<bool> SuppressGuard(bSuppressPersistence, true);

	if (GConfig != nullptr)
	{
		GConfig->EmptySection(*SettingsSection, GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
	}

	for (const FManagedCVar& Managed : ManagedCVars)
	{
		if (IConsoleVariable* Variable = FindManagedCVar(Managed.Name))
		{
			Variable->Set(*Variable->GetDefaultValue(), ECVF_SetByConsole);
		}
	}
}

} // namespace UE

#endif // !UE_BUILD_SHIPPING
