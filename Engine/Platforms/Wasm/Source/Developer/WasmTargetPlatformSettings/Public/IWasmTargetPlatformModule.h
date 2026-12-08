// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Interfaces/ITargetPlatformModule.h"
/**
 * Interface for WasmTargetPlatformModule module.
 */
class IWasmTargetPlatformModule
	: public ITargetPlatformModule
{
public:
	/**
	 * Refresh the list of HTML5 browsers that exist on the system
	 */
	virtual void RefreshAvailableDevices() = 0;

protected:

	/**
	 * Virtual destructor
	 */
	virtual ~IWasmTargetPlatformModule( ) = default;
};
