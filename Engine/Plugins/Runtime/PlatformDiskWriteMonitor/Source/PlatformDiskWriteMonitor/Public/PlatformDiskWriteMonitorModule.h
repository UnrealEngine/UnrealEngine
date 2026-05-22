// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "PlatformDiskWriteMonitorProvider.h"

class IDiskWriteMonitorProvider;

class IPlatformDiskWriteMonitorModule : public IModuleInterface
{
public:
	static IPlatformDiskWriteMonitorModule& Get()
	{
		return FModuleManager::GetModuleChecked<IPlatformDiskWriteMonitorModule>("PlatformDiskWriteMonitor");
	}

	static bool IsAvailable()
	{
		return FModuleManager::Get().IsModuleLoaded("PlatformDiskWriteMonitor");
	}

	// Returns the active platform provider, or nullptr if none is registered.
	virtual IDiskWriteMonitorProvider* GetProvider() const = 0;

	// Returns the stats snapshot captured at the start of the last frame.
	virtual const FDiskWriteStats& GetLatestWriteStats() const = 0;
};
