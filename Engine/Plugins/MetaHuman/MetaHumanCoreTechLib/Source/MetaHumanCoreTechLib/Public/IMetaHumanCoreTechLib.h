// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

class IMetaHumanResourceArchive;


/**
 * The public interface to this module.  In most cases, this interface is only public to sibling modules 
 * within this plugin.
 */
class IMetaHumanCoreTechLib : public IModuleInterface
{

public:

	/**
	 * Singleton-like access to this module's interface.  This is just for convenience!
	 * Beware of calling this during the shutdown phase, though.  Your module might have been unloaded already.
	 *
	 * @return Returns singleton instance, loading the module on demand if needed
	 */
	static inline IMetaHumanCoreTechLib& Get()
	{
		// Not UE_MODULE_NAME: this header is compiled into calling modules, where that macro names the caller.
		return FModuleManager::LoadModuleChecked< IMetaHumanCoreTechLib >("MetaHumanCoreTechLib");
	}

	/**
	 * Checks to see if this module is loaded and ready.  It is only valid to call Get() if IsAvailable() returns true.
	 *
	 * @return True if the module is loaded and ready to use
	 */
	static inline bool IsAvailable()
	{
		return FModuleManager::Get().IsModuleLoaded( "MetaHumanCoreTechLib" );
	}

	/**
	 * Makes the core tech read every file under InMountDir from InArchive instead of the file system, so a model
	 * directory can ship as a single file. Pass the same directory to the core tech as for loose files.
	 * Files under InMountDir that are not in the archive are reported missing.
	 */
	virtual bool MountResourceArchive(const FString& InMountDir, TSharedRef<IMetaHumanResourceArchive> InArchive) = 0;

	/** Removes a mount added with the same directory and archive. Returns false if no such mount exists. */
	virtual bool UnmountResourceArchive(const FString& InMountDir, const TSharedRef<IMetaHumanResourceArchive>& InArchive) = 0;
};

