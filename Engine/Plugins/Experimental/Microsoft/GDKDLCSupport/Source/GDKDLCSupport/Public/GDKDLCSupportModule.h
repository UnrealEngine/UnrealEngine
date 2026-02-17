// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Delegates/Delegate.h"
#include "GDKRuntimeModule.h"

typedef TFunction<void(FName, bool)> FGDKDLCMountedCallback;
typedef TMulticastDelegate<void(FName, FPlatformUserId )> FGDKDLCLicenseLostDelegate;

class GDKDLCSUPPORT_API IGDKDLCSupportModule : public IModuleInterface
{
public:
	/**
	 * Singleton-like access to the MS Gaming Runtime module instance
	 * @return Returns IGDKDLCSupportModule singleton instance, loading the module on demand if needed
	 */
	static inline IGDKDLCSupportModule& Get()
	{
		return FModuleManager::LoadModuleChecked<IGDKDLCSupportModule>("GDKDLCSupport");
	}

#if WITH_GRDK

	/** NOTE: GDK DLC support is experimental and the API is subject to change **/

	// determines whether the given DLC is available
	virtual bool IsDLCAvailable( FName DLCName ) const = 0;

	// query if the given DLC license is valid
	virtual bool IsDLCLicenseValid( FName DLCName ) const = 0;

	// determines whether the given DLC is mounted
	virtual bool IsDLCMounted( FName DLCName ) const = 0;

	// start asyncronsouly mounting the given DLC (not necessary with GDK.DLC.MountOnStartup / GDK.DLC.MountAtRuntime)
	// can also be used to reaquire DLC license after it has been lost
	virtual bool MountDLC( FName DLCName, FGDKDLCMountedCallback OnMounted = nullptr ) const = 0;

	// returns the file system mount point for the given DLC
	virtual FString GetDLCRoot( FName DLCName ) const = 0;

	// returns the list of all known DLC
	virtual TArray<FName> GetAllDLCNames() const = 0;

	// when using GDK.DLC.AutoAcquireLicense, specifies the user who's credentials will be used
	// note that this user may not actually need a license for the DLC as long as there is *a* user who's signed into the console has a license (they don't even need to be signed into the game)
	virtual void SetStoreUserForDLC( FPlatformUserId PlatformUserId ) const = 0;

	// called when DLCs license is lost. this typically happens when the last user who has a license to the DLC signs out (does not apply to sideloaded DLC)
	virtual FGDKDLCLicenseLostDelegate& OnDLCLicenseLost() const = 0;

#endif
};

