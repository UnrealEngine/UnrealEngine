// Copyright Epic Games, Inc. All Rights Reserved.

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

struct FDelayedAutoRegisterHelper
{

	CORE_API FDelayedAutoRegisterHelper(EDelayedRegisterRunPhase RunPhase, TFunction<void()> RegistrationFunction, const bool bRerunOnLiveCodingReload = false);

	/** Overload that provides the phase being registered at the time the function is called.  */
	CORE_API FDelayedAutoRegisterHelper(EDelayedRegisterRunPhase RunPhase, TFunction<void(const EDelayedRegisterRunPhase)> RegistrationFunction, const bool bRerunOnLiveCodingReload = false);

	static CORE_API void RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase RunPhase);

	/** 
	* Returns true if the provided Phase has completed and all registered delegates have been called. 
	* Phases that can run more than once (i.e. Phase >= EDelayedRegisterRunPhase::NumRunOncePhases) are marked as completed
	* after running once, and remain set as completed. Returns false otherwise.
	*/
	static CORE_API bool HasCompletedEngineInitPhase(const EDelayedRegisterRunPhase RunPhase);
};

