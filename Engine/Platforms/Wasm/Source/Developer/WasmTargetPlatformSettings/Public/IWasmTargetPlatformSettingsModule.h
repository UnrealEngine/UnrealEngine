// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.7)

#pragma once

#include "Interfaces/ITargetPlatformSettingsModule.h"

class IWasmTargetPlatformSettingsModule : public ITargetPlatformSettingsModule
{
public:
	virtual ITargetPlatformSettings* GetSettings() const = 0;
};
