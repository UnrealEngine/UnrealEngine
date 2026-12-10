// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringFwd.h"

namespace UE::Fuel::PythonSupport
{
	/**
	 * Binds Python's resolvers for unreal.<Name> misses and extension method misses, so a miss starts the module that
	 * would supply the name, and unbinds them at shutdown. Also holds back the start-up script of a plugin none of
	 * whose modules this host has started, until one of them starts. Call once boot can start modules on demand.
	 */
	void BindResolvers();

	/**
	 * Runs the held-back start-up scripts whose plugins have had a module loaded since. OnDemandModules calls it when its
	 * outermost module start finishes, and each command calls it when it ends; a tick does it too, in hosts that tick.
	 * Game thread only.
	 */
	void RunReadyStartupScripts();

	/**
	 * Releases a held-back start-up script, deferred or released but not run yet, if PackageName is under that plugin's
	 * Python package (/<Plugin>/Python/...), where the script's Python types live: content saved with one of them imports
	 * from there, so the script has to run before that content loads. Queues it for RunStartupScriptsForImports.
	 * Returns false when no held-back script owns the package or its content module was unloaded meanwhile. Game
	 * thread only.
	 */
	bool ReleaseStartupScriptForPackage(FStringView PackageName);

	/**
	 * Runs the start-up scripts ReleaseStartupScriptForPackage queued, before the content importing their types loads.
	 * From PostLoad, where a script can't call reflected functions, they wait for the next drain of ready scripts
	 * instead. Game thread only.
	 */
	void RunStartupScriptsForImports();
}
