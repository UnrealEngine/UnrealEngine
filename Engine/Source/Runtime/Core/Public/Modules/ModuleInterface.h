// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM/Defines.h"
#include "CoreTypes.h"

/**
 * Interface class that all module implementations should derive from. This is used to initialize a module after it's
 * been loaded, and also to clean it up before the module is unloaded. Callbacks are invoked at the following times.
 * PostStartup normally follows StartupModule, but is deferred - and batched - until the object system is ready when the
 * module loads before that point (see PostStartupModuleUObjects below); when deferred it can also run after
 * PostLoadCallback, so its column position below is not a firm ordering guarantee. Its "Yes" entries are conditional:
 * they require a process that readies the object system by calling FModuleManager::StartProcessingNewlyLoadedObjects. A Core-only
 * program that never brings up CoreUObject gets StartupModule but never PostStartupModuleUObjects, and a module unloaded
 * or abandoned while its deferred callback is still queued does not receive it unless it is reloaded before the drain.
 *
 * Operation                                         | Startup | PostStartup | PostLoad | PreUnload | Shutdown |
 * --------------------------------------------------|---------|-------------|----------|-----------|----------|
 * Engine Startup                                    | Yes     | Yes         | No       | ----      | ----     |
 * Engine Shutdown                                   | ----    | ----        | ----     | Yes       | Yes      |
 * Hot Reload (Legacy)                               | Yes     | Yes         | Yes      | Yes       | Yes      |
 * Live Coding                                       | No      | No          | No       | No        | No       |
 * CCmd Load                                         | Yes     | Yes         | Yes      | ----      | ----     |
 * CCmd Unload                                       | ----    | ----        | ----     | Yes       | Yes      |
 * CCmd Reload                                       | Yes     | Yes         | Yes      | Yes       | Yes      |
 * FModuleManager::LoadModule                        | Yes     | Yes         | No       | ----      | ----     |
 * FModuleManager::LoadModuleChecked                 | Yes     | Yes         | No       | ----      | ----     |
 * FModuleManager::LoadModuleWithCallback            | Yes     | Yes         | Yes      | ----      | ----     |
 * FModuleManager::LoadModulePtr                     | Yes     | Yes         | No       | ----      | ----     |
 * FModuleManager::LoadModuleWithFailureReason       | Yes     | Yes         | No       | ----      | ----     |
 * FModuleManager::UnloadModule                      | ----    | ----        | ----     | No        | Yes      |
 * FModuleManager::UnloadOrAbandonModuleWithCallback | ----    | ----        | ----     | Yes       | Yes      |
 * FModuleManager::AbandonModule                     | ----    | ----        | ----     | No        | Yes      |
 * FModuleManager::AbandonModuleWithCallback         | ----    | ----        | ----     | Yes       | Yes      |
 */
class AUTORTFM_OVERRIDE_MAY_DISABLE IModuleInterface
{
public:

	/**
	 * Note: Even though this is an interface class we need a virtual destructor here because modules are deleted via a
	 * pointer to this interface.
	 */
	virtual ~IModuleInterface() = default;

	/**
	 * Called after the module is loaded. Occurs in all loading situations, including engine startup, loading or
	 * reloading via console commands, hot reloading, and explicit requests through @ref FModuleManager public API.
	 * @ref FModuleManager::CurrentModule is guaranteed to be set when this is called.
	 *
	 * Load dependent modules here, and they will be guaranteed to be available during ShutdownModule. ie:
	 *
	 * FModuleManager::Get().LoadModuleChecked(TEXT("HTTP"));
	 */
	virtual void StartupModule()
	{
	}

	/**
	 * Similar to StartupModule, but called late enough that the UObject classes defined in this module are safe
	 * to use, in both modular and monolithic builds. If a message/warning/ensure/check fires in CheckEarlyAccess,
	 * you may need to move code from StartupModule to PostStartupModuleUObjects.
	 *
	 * Not guaranteed to run. It needs a process that readies the object system (calls
	 * FModuleManager::StartProcessingNewlyLoadedObjects); a Core-only program that never does gets StartupModule but
	 * not this. A module unloaded or abandoned while its deferred callback is still queued is skipped too, yet
	 * ShutdownModule still runs - so if you move an acquisition here, guard its release against the case where this
	 * never ran instead of assuming a balanced pair.
	 *
	 * Avoid loading other modules from here. Depending on when the object system became ready, this runs either inline
	 * right after StartupModule - before this module's load order is assigned and before it is flagged ready for other
	 * threads - or later in a deferred pass, after both. So don't assume a fixed shutdown order for a module loaded from
	 * the hook. IsModuleLoaded reports it as loaded on either path (that only tests that StartupModule has run), but on
	 * the immediate path a cross-thread readiness check will not yet see it.
	 */
	virtual void PostStartupModuleUObjects()
	{
	}

	/**
	 * Called before the module is unloaded. Occurs during engine shutdown, hot reloading, and unloading or reloading
	 * via console commands. During engine shutdown this is called for all modules before ShutdownModule is called for
	 * any module. During engine shutdown, this is called in reverse order that modules finish StartupModule. Is not
	 * called for explicit @ref FModuleManager::UnloadModule and @ref FModuleManager::AbandonModule requests.
	 */
	virtual void PreUnloadCallback()
	{
	}

	/**
	 * Called after the module has been reloaded. Occurs during hot reloading and loading or reloading via console
	 * commands. Not called during engine startup or explicit requests through @ref FModuleManager public API, other
	 * than @ref FModuleManager::LoadModuleWithCallback.
	 */
	virtual void PostLoadCallback()
	{
	}

	/**
	 * Called before the module is unloaded. Occurs in all unloading situations, including hot reloading, unloading or
	 * reloading via console commands, explicit requests through @ref FModuleManager public API, and engine shutdown.
	 * During engine shutdown, this is called in reverse order that modules finish StartupModule. This means that, as
	 * long as a module references dependent modules in it's StartupModule, it can safely reference those dependencies
	 * in ShutdownModule as well.
	 */
	virtual void ShutdownModule()
	{
	}

	/**
	 * Override this to set whether your module is allowed to be unloaded on the fly
	 *
	 * @return Whether the module supports shutdown separate from the rest of the engine.
	 */
	virtual bool SupportsDynamicReloading()
	{
		return true;
	}

	/**
	 * Override this to set whether your module would like cleanup on application shutdown
	 *
	 * @return Whether the module supports shutdown on application exit
	 */
	virtual bool SupportsAutomaticShutdown()
	{
		return true;
	}

	/**
	 * Returns true if this module hosts gameplay code
	 *
	 * @return True for "gameplay modules", or false for engine code modules, plugins, etc.
	 */
	virtual bool IsGameModule() const
	{
		return false;
	}
};
