// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

#include "CoreMinimal.h"
#include "Features/IModularFeatures.h"
#include "Misc/ScopeExit.h"
#include "Misc/TVariant.h"
#include "Modules/ModuleManager.h"

class IMessageBusTester;
class IMessageBusTesterLogger;

#define UE_API MESSAGEBUSTESTEREDITOR_API

class IMessageBusTesterEditorModule : public IModuleInterface
{
public:
	/**
	 * Singleton-like access to this module's interface.  This is just for convenience!
	 * Beware of calling this during the shutdown phase, though.  Your module might have been unloaded already.
	 *
	 * @return Returns singleton instance, loading the module on demand if needed
	 */
	static UE_API IMessageBusTesterEditorModule& Get()
	{
		return FModuleManager::LoadModuleChecked<IMessageBusTesterEditorModule>("MessageBusTesterEditor");
	}

	/**
	 * Checks to see if this module is loaded and ready.  It is only valid to call Get() during shutdown if IsAvailable() returns true.
	 *
	 * @return True if the module is loaded and ready to use
	 */
	static UE_API bool IsAvailable()
	{
		return FModuleManager::Get().IsModuleLoaded("MessageBusTesterEditor");
	}

	UE_API virtual void DisplayMessageBusTester() = 0;
};

#undef UE_API
