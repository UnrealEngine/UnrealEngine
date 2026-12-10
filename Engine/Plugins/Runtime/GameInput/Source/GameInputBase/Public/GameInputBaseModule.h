// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"		// For TMulticastDelegate
#include "HAL/CriticalSection.h"
#include "Modules/ModuleInterface.h"
#include "GameInputBaseIncludes.h"

#define UE_API GAMEINPUTBASE_API

class FGameInputHapticEndpointFactory;

class FGameInputBaseModule : public IModuleInterface
{
public:

	static UE_API FGameInputBaseModule& Get();

	/** Returns true if this module is loaded (aka available) by the FModuleManager */
	static UE_API bool IsAvailable();

	//~ Begin IModuleInterface interface
	UE_API virtual void StartupModule() override;
	UE_API virtual void ShutdownModule() override;
	//~ End IModuleInterface interface

	/** 
	* Pointer to the static IGameInput that is created upon module startup.
	*/
	static UE_API IGameInput* GetGameInput();

	/**
	 * Delegate which is called after the creation of the IGameInput object from the game input library.
	 */
	TMulticastDelegate<void(IGameInput*)> OnGameInputCreation;

	/**
	 * Returns the haptic endpoint factory, or null if haptic support is disabled.
	 * Created during StartupModule so it is registered before the audio device initializes.
	 */
	FGameInputHapticEndpointFactory* GetHapticFactory() const { return HapticAudioFactory.Get(); }

protected:

	UE_API void InitializeGameInputKeys();

#if PLATFORM_WINDOWS
	static UE_API FCriticalSection GameInputCreationLock;
#endif // PLATFORM_WINDOWS

	void InitializeHapticAudioFactory();
	void ShutdownHapticAudioFactory();

	TUniquePtr<FGameInputHapticEndpointFactory> HapticAudioFactory;
};

#undef UE_API
