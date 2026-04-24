// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IMediaProfileModule.h"
#include "Modules/ModuleManager.h"
#include "Profile/MediaProfileManager.h"

DECLARE_LOG_CATEGORY_EXTERN(LogMediaProfile, Log, All);

class FMediaProfileModule : public IMediaProfileModule
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	
	virtual IMediaProfileManager& GetProfileManager() override { return MediaProfileManager;}
	
private:
	void RegisterSettings();
	void UnregisterSettings();
	
	void ApplyStartupMediaProfile();
	void RemoveStartupMediaProfile();
	
	/** Fixes up all saved config properties for UMediaProfileSettings and UMediaProfileUserSettings which may still be saved under the old MFU package name */
	void FixupRedirectedConfigs();
	
	/** Fixes up all UMediaProfile, UProxyMediaSource, and UProxyMediaOutput assets which may still be saved under the old MFU package name */
	void FixupRedirectedAssets();
	
private:
	FMediaProfileManager MediaProfileManager;
	FDelegateHandle InitHandle;
};
