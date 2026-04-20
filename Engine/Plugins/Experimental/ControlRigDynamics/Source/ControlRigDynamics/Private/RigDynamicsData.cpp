// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigDynamicsData.h"

#include "RigDynamicsObjectVersion.h"

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsColliderBox& Data)
{
	Ar << Data.Name;
	Ar << Data.TM;
	Ar << Data.Extents;
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsColliderCapsule& Data)
{
	Ar << Data.Name;
	Ar << Data.TM;
	Ar << Data.Radius;
	Ar << Data.Length;
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsColliderPlane& Data)
{
	Ar << Data.Name;
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::PlaneDefinition)
	{
		Ar << Data.TM;
	}
	else
	{
		FVector Junk;
		Ar << Junk;
		Ar << Junk;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::PlaneExtents)
	{
		Ar << Data.Extents;
	}
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsColliderCollection& Data)
{
	Ar << Data.Boxes;
	Ar << Data.Capsules;
	Ar << Data.Planes;
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsSimulationSpaceSettings& Data)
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
	Ar << Data.PositionChangeThresholdForTeleport;
	Ar << Data.OrientationChangeThresholdForTeleport;
	Ar << Data.LinearDragMultiplier;
	Ar << Data.AngularDragMultiplier;
	Ar << Data.ExternalLinearDrag;
	Ar << Data.ExternalLinearVelocity;
	Ar << Data.ExternalAngularVelocity;
	Ar << Data.ExternalTurbulenceVelocity;
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsSolverSettings& Data)
{
	Ar << Data.Gravity;
	Ar << Data.MaxTimeStep;
	Ar << Data.MaxNumSteps;
	Ar << Data.NumIterations;
	Ar << Data.NumConstraintSubIterations;
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::BonePositionAndOrientationSetting)
	{
		Ar << Data.bSetBoneOrientations;
		Ar << Data.bSetBonePositions;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::SimulationSpace)
	{
		Ar << Data.SimulationSpace;
		Ar << Data.CollisionSpace;
		Ar << Data.SpaceBone;
		Ar << Data.Colliders;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::ResetDetection)
	{
		Ar << Data.PositionThresholdForReset;
		Ar << Data.KinematicSpeedThresholdForReset;
	}
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsVisualizationSettings& Data)
{
	Ar << Data.bEnableVisualization;
	Ar << Data.LineThickness;
	Ar << Data.ShapeDetail;
	Ar << Data.bShowParticles;
	Ar << Data.bShowColliders;
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::ParticleValueDisplay)
	{
		Ar << Data.ParticleValueDisplay;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::ConstraintVisualization)
	{
		Ar << Data.bShowSkeletalConstraints;
		Ar << Data.bShowHardConstraints;
		Ar << Data.bShowSoftConstraints;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::AngleLimitVisualization)
	{
		Ar << Data.bShowAngleLimits;
	}
	return Ar;
}
