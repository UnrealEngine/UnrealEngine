// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

template <typename FuncType> class TFunction;

enum class EDelayedRegisterRunPhase : uint8
{
	StartOfEnginePreInit,
	FileSystemReady,
	TaskGraphSystemReady,
	StatSystemReady,
	IniSystemReady,
	EarliestPossiblePluginsLoaded,
	PreRHIInit,
	ShaderTypesReady,
	PreObjectSystemReady,
	DeviceProfileManagerReady, // Runs on the first UDeviceProfileManager::Get, which the UObject pass makes
	ObjectSystemReady,
	PostEngineInit, // After UEngine::Init, right after FCoreDelegates::OnPostEngineInit is broadcast
	EndOfEngineInit,

	NumRunOncePhases, // Phases before this are run once

	LiveCodingReload,

	NumPhases, 
};

/** When a registration that names its module runs, if the host holds registrations until their module starts. */
enum class EDelayedAutoRegisterMode : uint8
{
	/** AfterModuleStartup for ObjectSystemReady and later run-once phases; earlier phases run before most modules start, so their registrations run with the phase. */
	Default,
	/** Runs once its phase has run and its module has finished StartupModule. */
	AfterModuleStartup,
};

/** Whether the engine holds registrations that name their module until it starts. Set by the host before the first phase. */
enum class EDelayedAutoRegisterModuleHold : uint8
{
	/** Every registration runs when its phase runs. */
	Off,
	/** As Off, but logs each registration that On would still be holding at the end of engine init. */
	ReportOnly,
	/** Registrations whose module hasn't started are held until it finishes StartupModule. */
	On,
};

struct FDelayedAutoRegisterHelper
{

	CORE_API FDelayedAutoRegisterHelper(EDelayedRegisterRunPhase RunPhase, TFunction<void()> RegistrationFunction, const bool bRerunOnLiveCodingReload = false);

	/** Overload that provides the phase being registered at the time the function is called.  */
	CORE_API FDelayedAutoRegisterHelper(EDelayedRegisterRunPhase RunPhase, TFunction<void(const EDelayedRegisterRunPhase)> RegistrationFunction, const bool bRerunOnLiveCodingReload = false);

	/**
	 * Overloads for a registration that belongs to a module: pass UE_MODULE_NAME. A host that starts modules on demand can
	 * then hold it until that module has started (see SetModuleHold and EDelayedAutoRegisterMode). Leave the module out for
	 * a registration that must run whether or not its module starts, such as one that other modules or asset loading rely on.
	 */
	CORE_API FDelayedAutoRegisterHelper(EDelayedRegisterRunPhase RunPhase, const ANSICHAR* ModuleName, TFunction<void()> RegistrationFunction, const bool bRerunOnLiveCodingReload = false,
		EDelayedAutoRegisterMode Mode = EDelayedAutoRegisterMode::Default);
	CORE_API FDelayedAutoRegisterHelper(EDelayedRegisterRunPhase RunPhase, const ANSICHAR* ModuleName, TFunction<void(const EDelayedRegisterRunPhase)> RegistrationFunction, const bool bRerunOnLiveCodingReload = false,
		EDelayedAutoRegisterMode Mode = EDelayedAutoRegisterMode::Default);

	static CORE_API void RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase RunPhase);

	/** 
	* Returns true if the provided Phase has completed and all registered delegates have been called. 
	* Phases that can run more than once (i.e. Phase >= EDelayedRegisterRunPhase::NumRunOncePhases) are marked as completed
	* after running once, and remain set as completed. Returns false otherwise.
	*/
	static CORE_API bool HasCompletedEngineInitPhase(const EDelayedRegisterRunPhase RunPhase);

	/**
	* Sets whether registrations that name their module wait for it to start, for a host that starts modules on demand.
	* Call on the game thread before the first phase runs. Off by default; in a host that doesn't call this,
	* -DelayedAutoRegisterReport selects ReportOnly.
	*/
	static CORE_API void SetModuleHold(EDelayedAutoRegisterModuleHold Hold);

	/** Logs every registration that is held, or with ReportOnly would be held, for a module that hasn't started. Returns how many. */
	static CORE_API int32 LogHeldRegistrations(const TCHAR* When);
};
