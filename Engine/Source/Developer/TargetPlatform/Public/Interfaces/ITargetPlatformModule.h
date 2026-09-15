// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformSettings.h"


class ITargetPlatformControlsModule;
class ITargetPlatformSettingsModule;
class ITargetPlatformControls;
/**
 * Interface for target platform modules.
 */
class ITargetPlatformModule
	: public IModuleInterface
{

public:

	/** Virtual destructor. */
	// Pragmas because destroying the deprecated PlatformSettings member is implicit here, which would
	// otherwise warn in every translation unit that includes this header.
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	virtual ~ITargetPlatformModule()
	{
		for (ITargetPlatform* TP : AllTargetPlatforms)
		{
			delete TP;
		}
		AllTargetPlatforms.Empty();
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	/**
	 * Gets the module's target platforms. This should be overridden by each platform, but 
	 * currently, we are re-using the single internal GetTargetPlatform method the old TPModules will implement
	 *
	 * @return The target platform.
	 */
	TArray<ITargetPlatform*> GetTargetPlatforms()
	{
		if (AllTargetPlatforms.Num() == 0)
		{
			// Still forwarded while deprecated, so a module that populates PlatformSettings itself
			// keeps working until the member is removed.
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			GetTargetPlatforms(AllTargetPlatforms, PlatformSettings, PlatformControls);
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
		}

		return AllTargetPlatforms;
	}

	UE_DEPRECATED(6.0, "PlatformSettings is no longer populated. Reach a platform's Settings through its Controls (ITargetPlatformControls::GetTargetPlatformSettings), or ask the manager for them directly. PlatformControls is expected to follow once ITargetPlatform itself is removed in favour of the Settings/Controls pair.")
	TArray<ITargetPlatformSettings*> PlatformSettings;

	TArray<ITargetPlatformControls*> PlatformControls;

protected:

	/**
	 * This is where each platform module will fill out an array
	*/
	virtual void GetTargetPlatforms(TArray<ITargetPlatform*>& TargetPlatforms) = 0;
	virtual void GetTargetPlatforms(TArray<ITargetPlatform*>& TargetPlatforms, TArray<ITargetPlatformSettings*> TargetPlatformSettings, TArray<ITargetPlatformControls*> TargetPlatformControls)
	{
		GetTargetPlatforms(TargetPlatforms);
	}
private:
	/** Holds the target platforms. */
	TArray<ITargetPlatform*> AllTargetPlatforms;
};
