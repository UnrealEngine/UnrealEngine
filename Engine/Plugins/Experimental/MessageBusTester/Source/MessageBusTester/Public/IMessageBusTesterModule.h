// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

class IMessageBusTester;
class IMessageBusTesterLogger;

#define UE_API MESSAGEBUSTESTER_API

class UE_API IMessageBusTesterModule : public IModuleInterface
{
public:	
	/**
	 * Singleton-like access to this module's interface.  This is just for convenience!
	 * Beware of calling this during the shutdown phase, though.  Your module might have been unloaded already.
	 *
	 * @return Returns singleton instance, loading the module on demand if needed
	 */
	static inline IMessageBusTesterModule& Get()
	{
		return FModuleManager::LoadModuleChecked<IMessageBusTesterModule>(ModuleName);
	}

	/**
	 * Checks to see if this module is loaded and ready.  It is only valid to call Get() during shutdown if IsAvailable() returns true.
	 *
	 * @return True if the module is loaded and ready to use
	 */
	static inline bool IsAvailable()
	{
		return FModuleManager::Get().IsModuleLoaded(ModuleName);
	}

	/**
	 * Returns the MessageBus tester instance
	 */
	virtual IMessageBusTester& GetMessageBusTester() = 0;

	virtual IMessageBusTesterLogger& GetLogger() = 0;

private:
	
	static const FName ModuleName;
};

#undef UE_API
