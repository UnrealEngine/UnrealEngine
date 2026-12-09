// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Build.h"
#include "Modules/ModuleManager.h"
#include "Stats/Stats.h"

/**
 * Whether the "showdebug EnhancedInput" / "showdebug InputSettings" HUD output is compiled in.
 *
 * This deliberately stays enabled in Test builds, unlike ENABLE_DRAW_DEBUG. Everything the Enhanced Input
 * debug HUD draws is text on the debug canvas, which is cheap and available in Test. The one expensive part
 * is the input modifier visualization textures, and those are gated separately behind WITH_EDITOR in
 * IEnhancedInputSubsystemInterface::ShowMappingContextDebugInfo, so a Test build gets the text-only display.
 */
#ifndef ENABLE_ENHANCED_INPUT_DEBUG_HUD
	#define ENABLE_ENHANCED_INPUT_DEBUG_HUD (!UE_BUILD_SHIPPING || WITH_EDITOR)
#endif

#define UE_API ENHANCEDINPUT_API

class UEnhancedInputLibrary;
struct FKey;

class APlayerController;

ENHANCEDINPUT_API DECLARE_LOG_CATEGORY_EXTERN(LogEnhancedInput, Log, All);

struct FEnhancedInputKeys
{
	// Combo FKey that serves as the key combo triggers are automatically mapped to - is not action bindable
	UE_DEPRECATED(5.8, "The combo trigger and key have been deprecated")
	static UE_API const FKey ComboKey;
};

/**
 * The public interface to this module
 */
class IEnhancedInputModule : public IModuleInterface
{

public:

	/**
	 * Singleton-like access to this module's interface.  This is just for convenience!
	 * Beware of calling this during the shutdown phase, though.  Your module might have been unloaded already.
	 *
	 * @return Returns singleton instance, loading the module on demand if needed
	 */
	static inline IEnhancedInputModule& Get()
	{
		QUICK_SCOPE_CYCLE_COUNTER(STAT_IEnhancedInputModule_Get);
		static IEnhancedInputModule& Singleton = FModuleManager::LoadModuleChecked< IEnhancedInputModule >("EnhancedInput");
		return Singleton;
	}

	/**
	 * Checks to see if this module is loaded and ready.  It is only valid to call Get() if IsAvailable() returns true.
	 *
	 * @return True if the module is loaded and ready to use
	 */
	static inline bool IsAvailable()
	{
		QUICK_SCOPE_CYCLE_COUNTER(STAT_IEnhancedInputModule_IsAvailable);
		return FModuleManager::Get().IsModuleLoaded("EnhancedInput");
	}

	virtual UEnhancedInputLibrary* GetLibrary() = 0;

};

#undef UE_API
