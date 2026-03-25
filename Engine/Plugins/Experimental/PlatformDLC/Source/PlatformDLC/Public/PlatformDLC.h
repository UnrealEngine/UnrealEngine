// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "Modules/ModuleInterface.h"

// main interface for Platform DLC
// note: API may be subject to change while this plugin is experimental
class IPlatformDLC
{
public:
	virtual ~IPlatformDLC() = default;

	enum class ENotification
	{
		Entitlement, // true = entitlement gained, false = lost
		Mounted,     // whether the DLC has been successfully mounted and can now be used
		Unmounted,   // whether the DLC has been successfully unmounted
		Downloaded,  // whether the DLC has been successfully downloaded and can now be mounted (note if AutoMount is configured, this will happen automatically)
		Uninstalled, // whether the DLC has been successfully uninstalled
	};
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnDLCNotification, FName, ENotification, bool/*success*/ )


	// "initialize te platform DLC
	virtual void Initialize() = 0;

	// shutdown the platform DLC and clean up resources
	virtual void Shutdown() = 0;

	// determines whether the platform DLC has finished initializing
	virtual bool IsInitialized() const = 0;


	// query if we have entitlement to download & mount the given DLC
	virtual bool HasEntitlement( FName DLCName ) const = 0;

	// determines whether the given DLC is mounted
	virtual bool IsMounted( FName DLCName ) const = 0;

	// determines whether the given DLC is downloaded
	virtual bool IsDownloaded( FName DLCName ) const = 0;


	// called when there is a notification about DLC, such as mounting completion
	virtual FOnDLCNotification& OnNotification() = 0;


	// start asynchronously mounting the given DLC
	// can also be used to attempt entitlement reacquisition after it has been lost
	// returns true if the callback will be triggered, or false if the DLC is not known
	virtual bool Mount( FName DLCName ) = 0;

	// start asynchronously unmounting the given DLC. It is essential that the game is no longer using the DLC
	// returns true if the callback will be triggered, or false if the DLC is not known
	virtual bool Unmount( FName DLCName ) = 0;

	// start asynchronously downloading the given DLC. Depending on the platform you may reacquire entitlements before you can download.
	// returns true if the callback will be triggered, or false if the DLC is not known
	virtual bool Download( FName DLCName ) = 0;

	// start uninstalling the given DLC (may not work properly on all platforms. DLC must be unmounted first)
	// returns true if the callback will be triggered, or false if the DLC is not known
	virtual bool Uninstall( FName DLCName ) = 0;


	// determine the download size for the given DLC
	// returns true if the download size is available
	virtual bool GetDownloadSize( FName DLCName, uint64& OutCurrentInstallSize, uint64& OutFullInstallSize ) const = 0;

	// returns the file system mount point for the given DLC
	virtual FString GetRootDirectory( FName DLCName ) const = 0;

	// returns the list of all known DLC (regardless of whether downloaded / mounted)
	virtual TArray<FName> GetAllDLCNames() const = 0;

	// returns the list of all DLC that is ready for use (entitled, downloaded & mounted)
	virtual TArray<FName> GetMountedDLCNames() const = 0;

	// get the store id for the DLC (should be convertible to FUniqueOfferId)
	virtual FString GetStoreId( FName DLCName ) const = 0;


	// config section for Platform DLC settings
	static PLATFORMDLC_API const TCHAR* ConfigSectionName;
};


// interface for a platform DLC factory
class IPlatformDLCFactoryModule : public IModuleInterface
{
public:
	// get the platform DLC for this factory
	virtual TSharedPtr<IPlatformDLC> GetPlatformDLC() = 0;
};


PLATFORMDLC_API FString LexToString(IPlatformDLC::ENotification Notification);

