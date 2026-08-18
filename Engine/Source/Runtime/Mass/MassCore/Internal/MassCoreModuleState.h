// Copyright Epic Games, Inc. All Rights Reserved.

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
} // namespace UE::Mass::Private

#undef UE_API
