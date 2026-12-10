// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#include <atomic>

#define UE_API MASSCORE_API

namespace UE::Mass::Private
{
	/**
	 * True from the point a module owning Mass configuration (the MassEntity module today) has published
	 * its configured defaults (the UMassEntitySettings-driven mass.DefaultChunkMemorySize push) until that
	 * module shuts down. Read by load-order diagnostics (see FMassEntityManager::Initialize).
	 */
	extern UE_API std::atomic<bool> bModuleDefaultsPublished;

	/**
	 * Requests that the next FMassEntityManager::Initialize sweep the script structs for Mass element types again.
	 * Called by the module element ledger on each terminal compiled-in registration broadcast and at the end of its game-thread initialization.
	 * Code that makes a struct a Mass element outside those points, by creating it at runtime or re-parenting it, calls this once the struct is ready.
	 * A type nobody requests a sweep for is registered on first use.
	 * Callable from any thread.
	 */
	UE_API void MarkElementTypeSweepPending();
} // namespace UE::Mass::Private

#undef UE_API
