// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <atomic>

/**
 * Module-internal startup/shutdown plumbing: bind/unbind entry points for the hooks connecting the
 * Engine-free Mass types to their world-aware implementations, plus the module-lifecycle state those
 * hooks' consumers rely on. Everything here is driven by the MassEntity module's startup/shutdown.
 */

namespace UE::Mass
{
	namespace Private
	{
		/**
		 * True from the point the MassEntity module's startup has published the module-configured defaults
		 * (the UMassEntitySettings-driven mass.DefaultChunkMemorySize push) until module shutdown. Read by
		 * load-order diagnostics (see FMassEntityManager::Initialize).
		 */
		extern std::atomic<bool> bModuleDefaultsPublished;
	} // namespace Private

	/**
	 * Binds/unbinds the world-aware system-instance resolution behind UE::Mass::ResolveSystemInstanceHook
	 * (see MassSystemAccess.h). Implemented in MassSubsystemAccess.cpp.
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
