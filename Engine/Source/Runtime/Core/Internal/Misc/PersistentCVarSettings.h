// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Delegates/IDelegateInstance.h"
#include "Templates/UniquePtr.h"

class FAutoConsoleCommand;
class IConsoleVariable;

#if !UE_BUILD_SHIPPING

namespace UE
{

/**
 * A utility class to allow the users cvar changes to persist between game sessions.
 * 
 * This class collects the edits made to the cvars provided to it and saves them out to the per-user config files
 * so that they can be re-applied next session.
 * 
 * The restored settings use SetByConsoleVariablesIni priority and so can be overridden by the commandline.
 * Only edits via the console are persisted so commandline overrides will not be saved.
 *
 * This class is game thread only. The managed cvars must only be set from the game thread as the change callback
 * runs synchronously inside the setter.
 *
 * This is intended for development tools only and will not be available in shipping configuration.
 */
class FPersistentCVarSettings
{
public:
	/**
	 * Resolves the managed cvars, starts watching them for console edits, and applies any previously saved values.
	 *
	 * @param InSettingsSection		Config section under GGameUserSettingsIni where the values are stored.
	 * @param InCVarNames			Names of the cvars whose console edits are persisted. Also used as the config keys.
	 * @param InResetCommandName	Optional console command that clears the saved values and restores the built-in
	 *								defaults. Pass nullptr to register no command.
	 * @param InResetCommandHelp	Help text shown for the reset command.
	 */
	CORE_API FPersistentCVarSettings(
		const TCHAR* InSettingsSection,
		TConstArrayView<const TCHAR*> InCVarNames,
		const TCHAR* InResetCommandName = nullptr,
		const TCHAR* InResetCommandHelp = nullptr);

	CORE_API ~FPersistentCVarSettings();

	FPersistentCVarSettings(const FPersistentCVarSettings&) = delete;
	FPersistentCVarSettings& operator=(const FPersistentCVarSettings&) = delete;
	FPersistentCVarSettings(FPersistentCVarSettings&&) = delete;
	FPersistentCVarSettings& operator=(FPersistentCVarSettings&&) = delete;

	/** Clears the saved settings and restores the built-in default of every managed cvar. */
	CORE_API void ResetToDefault();

private:
	/**
	 * A managed cvar's name, which doubles as its config key, and this instance's entry in its OnChanged delegate.
	 *
	 * The console object is deliberately not cached here. Nothing guarantees that a cvar outlives this object, so
	 * it is always re-resolved from the name at the point of use.
	 */
	struct FManagedCVar
	{
		FString Name;

		/** Handle for this instance's entry in the cvar's multicast OnChanged delegate, so it can remove only its own. */
		FDelegateHandle OnChangedHandle;
	};

	/** Applies any previously saved values */
	void Load();

	/**
	 * Change callback shared by every managed cvar, invoked with the index of the entry it was bound for. Persists
	 * the value only when the edit came from the console.
	 */
	void OnCVarChanged(IConsoleVariable* CVar, int32 ManagedIndex);

	/** Writes one cvar's current value into the saved config section and flushes it to disk. */
	void PersistCVar(const FManagedCVar& Managed, IConsoleVariable& CVar);

	FString SettingsSection;
	TArray<FManagedCVar> ManagedCVars;

	/**
	 * Set while values are applied programmatically (load and reset), so the change callback does not write those
	 * values straight back to the config. The callback fires synchronously inside Set on the game thread, so a
	 * plain flag is sufficient. The game thread requirement is asserted where the flag is used.
	 */
	bool bSuppressPersistence = false;

	/** Optional console command bound to ResetToDefault. Unregistered automatically when this object is destroyed. */
	TUniquePtr<FAutoConsoleCommand> ResetCommand;
};

} // namespace UE

#endif // !UE_BUILD_SHIPPING

