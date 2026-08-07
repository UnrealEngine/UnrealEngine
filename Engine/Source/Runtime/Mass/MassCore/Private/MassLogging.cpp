// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassLogging.h"
#include "Misc/AssertionMacros.h"

DEFINE_LOG_CATEGORY(LogMass);
DEFINE_STAT(STAT_Mass_Total);

namespace UE::Mass::Logging
{

std::atomic<const FHooks*> ActiveHooks = nullptr;

void BindHooks(const FHooks* Hooks)
{
	checkf(!Hooks || (Hooks->IsRecordingFn && Hooks->CategorizedLogFn && Hooks->RedirectFn)
		, TEXT("A bound UE::Mass::Logging::FHooks instance must have all its members set"));
	ActiveHooks.store(Hooks, std::memory_order_release);
}

} // namespace UE::Mass::Logging
