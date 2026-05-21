// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "PlatformWriteMonitorProvider.h"

class IPlatformWriteMonitorProvider;

class IPlatformWriteMonitorModule : public IModuleInterface
{
public:
	static IPlatformWriteMonitorModule& Get()
	{
		return FModuleManager::GetModuleChecked<IPlatformWriteMonitorModule>("PlatformWriteMonitor");
	}

	static bool IsAvailable()
	{
		return FModuleManager::Get().IsModuleLoaded("PlatformWriteMonitor");
	}

	// Returns the active platform provider, or nullptr if none is registered.
	virtual IPlatformWriteMonitorProvider* GetProvider() const = 0;

	// Returns the most recent write data
	virtual const FPlatformWriteInfo& GetLatestWriteInfo() const = 0;
};
