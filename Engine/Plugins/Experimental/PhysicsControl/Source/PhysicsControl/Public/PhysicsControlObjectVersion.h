// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Misc/Guid.h"

struct PHYSICSCONTROL_API FPhysicsControlObjectVersion
{
	enum Type
	{
		// Before any version changes were made
		BeforeCustomVersionWasAdded,

		ControlRigIncludeDriveInJoint,

		ControlRigRemoveCurrentDataFromPhysicsComponent,

		ControlRigUseAutomaticSolver,

		ControlRigAutomaticallyAddPhysicsComponents,

		ControlRigControlAddChildBodyComponentKey,

		ControlRigControlAddControlMultiplier,

		ControlRigSeparateOutJointFromBody,

		ControlRigSupportFullConstraintData,

		ControlRigSupportFullDriveConstraintData,

		ControlRigSupportNoCollisionBodies,

		ControlRigSupportBodyDamping,

		ControlRigCollisionHasMaterial,

		ControlRigBodyDynamicsHasDensity,

		ControlRigSolverSettingsIncludesCollisionBoundsExpansion,

		ControlRigDetectTeleportFromDistanceChange,

		ControlRigSpeedThresholdForReset,

		ControlRigResetCooldownFrames,

		ControlRigSimSpaceDragMultipliers,

		ControlRigAccelerationThresholdForReset,

		ControlRigRemoveResetCooldownFrames,

		// -----<new versions can be added above this line>-------------------------------------------------
		VersionPlusOne,
		LatestVersion = VersionPlusOne - 1
	};

	// The GUID for this custom version number
	const static FGuid GUID;

private:
	FPhysicsControlObjectVersion() {}
};
