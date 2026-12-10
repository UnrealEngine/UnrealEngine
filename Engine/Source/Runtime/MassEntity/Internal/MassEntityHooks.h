// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * Module-internal startup/shutdown plumbing: bind/unbind entry points for the hooks connecting the
 * Engine-free Mass types to their world-aware implementations. Everything here is driven by the
 * MassEntity module's startup/shutdown.
 */

namespace UE::Mass
{

	/**
	 * Binds/unbinds the world-aware system-instance resolution behind UE::Mass::ResolveSystemInstanceHook
	 * (see Mass/SystemAccess.h). Implemented in MassSubsystemAccess.cpp.
	 */
	void BindSystemAccessHooks();
	void UnbindSystemAccessHooks();
} // namespace UE::Mass

namespace UE::Mass::Utils
{
	/**
	 * Binds/unbinds the world-aware implementations behind the hooks declared in MassEntityUtils.h.
	 * Implemented in MassWorldUtils.cpp.
	 */
	void BindWorldUtilsHooks();
	void UnbindWorldUtilsHooks();
} // namespace UE::Mass::Utils
