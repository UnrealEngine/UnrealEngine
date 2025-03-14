// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Guid.h"

// Custom serialization version for all packages containing PoseSearch dependent asset types
struct POSESEARCH_API FPoseSearchCustomVersion
{
	enum Type
	{
		// Before any version changes were made in the plugin
		BeforeCustomVersionWasAdded = 0,

		// Deprecated FPoseSearchQueryTrajectory and FPoseSearchQueryTrajectorySample. This version matches the RouteId_MotionMatchingState2 event.
		DeprecatedTrajectoryTypes,

		// Added InterruptMode to posesearch debugger. This version matches the RouteId_MotionMatchingState3 event.
		AddedInterruptModeToDebugger,

		// -----<new versions can be added above this line>-------------------------------------------------
		VersionPlusOne,
		LatestVersion = VersionPlusOne - 1
	};

	// The GUID for this custom version number
	const static FGuid GUID;

private:
	FPoseSearchCustomVersion() {}
};
 