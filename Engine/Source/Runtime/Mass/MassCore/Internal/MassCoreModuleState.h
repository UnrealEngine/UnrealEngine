// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

#include <atomic>

namespace UE::Mass::Private
{
	/**
	 * True from the point a module owning Mass configuration (the MassEntity module today) has published
	 * its configured defaults (the UMassEntitySettings-driven mass.DefaultChunkMemorySize push) until that
	 * module shuts down. Read by load-order diagnostics (see FMassEntityManager::Initialize).
	 */
	extern MASSCORE_API std::atomic<bool> bModuleDefaultsPublished;
} // namespace UE::Mass::Private
