// Copyright Epic Games, Inc. All Rights Reserved.

#include "AI/MassEngineNavigationUtils.h"

#include "AI/NavigationSystemBase.h"
#include "Mass/ProcessingTypes.h"
#include "UObject/Object.h"

namespace UE::Mass::Navigation
{
	EProcessorExecutionFlags PruneClientExecutionFlagIfNeeded(const TNotNull<const UObject*> Owner, const EProcessorExecutionFlags InFlags)
	{
		// ShouldExecute intersects this with the world's flags, and a listen server's are Client|Server:
		// clearing the bit leaves Server to match on, where testing InFlags for Client would gate out an authoritative host.
		return FNavigationSystem::ShouldAllowClientSideNavigation(Owner->GetWorld())
			? InFlags
			: (InFlags & ~EProcessorExecutionFlags::Client);
	}
}
