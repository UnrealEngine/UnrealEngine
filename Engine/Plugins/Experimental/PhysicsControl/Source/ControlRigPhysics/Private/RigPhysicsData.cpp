// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsData.h"
#include "PhysicsControlObjectVersion.h"

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigPhysicsJoint& Data)
{
	Ar << Data.bEnable;
	Ar << Data.ParentBody;
	Ar << Data.bAutoCalculateParentOffset;
	Ar << Data.bAutoCalculateChildOffset;
	Ar << Data.ExtraParentOffset;
	Ar << Data.ExtraChildOffset;
	Ar << Data.LinearLimit;
	Ar << Data.AngularLimit;
	Ar << Data.bDisableCollision;
	Ar << Data.LinearProjectionAmount;
	Ar << Data.AngularProjectionAmount;
	Ar << Data.ParentInverseMassScale;
	if (Ar.CustomVer(FPhysicsControlObjectVersion::GUID) >= FPhysicsControlObjectVersion::ControlRigIncludeDriveInJoint)
	{
		Ar << Data.Drive;
	}
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigPhysicsSimulationSpaceSettings& Data)
{
	Ar << Data.SpaceMovementAmount;
	Ar << Data.VelocityScaleZ;
	Ar << Data.bClampLinearVelocity;
	Ar << Data.MaxLinearVelocity;
	Ar << Data.bClampAngularVelocity;
	Ar << Data.MaxAngularVelocity;
	Ar << Data.bClampLinearAcceleration;
	Ar << Data.MaxLinearAcceleration;
	Ar << Data.bClampAngularAcceleration;
	Ar << Data.MaxAngularAcceleration;
	Ar << Data.LinearAccelerationThresholdForTeleport;
	Ar << Data.AngularAccelerationThresholdForTeleport;
	Ar << Data.ExternalLinearDragV;
	Ar << Data.ExternalLinearVelocity;
	Ar << Data.ExternalAngularVelocity;
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigPhysicsSolverSettings& Data)
{
	Ar << Data.SimulationSpace;
	Ar << Data.CollisionSpace;
	Ar << Data.SpaceBone;
	Ar << Data.Collision;
	Ar << Data.Gravity;
	Ar << Data.PositionIterations;
	Ar << Data.VelocityIterations;
	Ar << Data.ProjectionIterations;
	Ar << Data.MaxNumRollingAverageStepTimes;
	Ar << Data.MaxDepenetrationVelocity;
	Ar << Data.FixedTimeStep;
	Ar << Data.MaxTimeSteps;
	Ar << Data.MaxDeltaTime;
	Ar << Data.bUseLinearJointSolver;
	Ar << Data.bSolveJointPositionsLast;
	Ar << Data.bUseManifolds;
	Ar << Data.DistanceThresholdForReset;
	if (Ar.CustomVer(FPhysicsControlObjectVersion::GUID) >= FPhysicsControlObjectVersion::ControlRigAutomaticallyAddPhysicsComponents)
	{
		Ar << Data.bAutomaticallyAddPhysicsComponents;
	}
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigPhysicsDrive& Data)
{
	Ar << Data.bEnable;
	Ar << Data.LinearStrength;
	Ar << Data.LinearDampingRatio;
	Ar << Data.LinearExtraDamping;
	Ar << Data.MaxForce;
	Ar << Data.AngularStrength;
	Ar << Data.AngularDampingRatio;
	Ar << Data.AngularExtraDamping;
	Ar << Data.MaxTorque;
	Ar << Data.SkeletalAnimationVelocityMultiplier;
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigPhysicsBodySolverSettings& Data)
{
	Ar << Data.PhysicsSolverComponentKey;
	Ar << Data.TargetBone;
	Ar << Data.SourceBone;
	if (Ar.CustomVer(FPhysicsControlObjectVersion::GUID) >= FPhysicsControlObjectVersion::ControlRigUseAutomaticSolver)
	{
		Ar << Data.bUseAutomaticSolver;
	}
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigPhysicsCollision& Data)
{
	Ar << Data.Boxes;
	Ar << Data.Spheres;
	Ar << Data.Capsules;
	return Ar;
}

//======================================================================================================================
void FRigPhysicsBodySolverSettings::OnRigHierarchyKeyChanged(
	const FRigHierarchyKey& InOldKey, const FRigHierarchyKey& InNewKey)
{
	if(InOldKey.IsComponent() && InNewKey.IsComponent())
	{
		if(PhysicsSolverComponentKey == InOldKey.GetComponent())
		{
			PhysicsSolverComponentKey = InNewKey.GetComponent();
		}
	}
	if(InOldKey.IsElement() && InNewKey.IsElement())
	{
		if(SourceBone == InOldKey.GetElement())
		{
			SourceBone = InNewKey.GetElement();
		}
		if(TargetBone == InOldKey.GetElement())
		{
			TargetBone = InNewKey.GetElement();
		}
	}
}