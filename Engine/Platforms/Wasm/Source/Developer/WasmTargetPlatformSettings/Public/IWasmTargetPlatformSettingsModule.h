// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/ITargetPlatformSettingsModule.h"

class IWasmTargetPlatformSettingsModule : public ITargetPlatformSettingsModule
{
public:
	virtual ITargetPlatformSettings* GetSettings() const = 0;
};
