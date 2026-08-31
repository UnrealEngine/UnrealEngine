// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/NotNull.h"

class UObject;
enum class EProcessorExecutionFlags : uint8;

namespace UE::Mass::Navigation
{
	/**
	 * Clears EProcessorExecutionFlags::Client from InFlags when the world Owner belongs to disallows client-side navigation,
	 * for processors whose work only matters where a navigation system exists.
	 * Meant to be called from UMassProcessor::GetExecutionFlagsInternal, which is the point where a world is known.
	 * @see FNavigationSystem::ShouldAllowClientSideNavigation
	 */
	MASSENGINE_API EProcessorExecutionFlags PruneClientExecutionFlagIfNeeded(TNotNull<const UObject*> Owner, EProcessorExecutionFlags InFlags);
}
