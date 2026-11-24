// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "IDeviceProfileSelectorModule.h"

/**
 * Implements the Mac Device Profile Selector module.
 */
class FMacDeviceProfileSelectorModule
	: public IDeviceProfileSelectorModule
{
public:

	//~ Begin IDeviceProfileSelectorModule Interface
	virtual const FString GetRuntimeDeviceProfileName() override;
	//~ End IDeviceProfileSelectorModule Interface

	virtual ~FMacDeviceProfileSelectorModule() = default;
};
