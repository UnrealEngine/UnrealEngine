// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigDynamicsData.h"

#include "RigDynamicsObjectVersion.h"

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsShapeBox& Data)
{
	Ar << Data.Name;
	Ar << Data.TM;
	Ar << Data.Extents;
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsShapeCapsule& Data)
{
	Ar << Data.Name;
	Ar << Data.TM;
	Ar << Data.Radius;
	Ar << Data.Length;
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsShapePlane& Data)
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
FArchive& operator <<(FArchive& Ar, FRigDynamicsShapeCollection& Data)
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
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::TeleportFlags)
	{
		Ar << Data.bTeleportFromLinearAcceleration;
		Ar << Data.bTeleportFromAngularAcceleration;
		Ar << Data.bTeleportFromPositionChange;
		Ar << Data.bTeleportFromOrientationChange;
	}
	else if (Ar.IsLoading())
	{
		// Pre-TeleportFlags the gate was "threshold > 0" - infer the toggle from the loaded value.
		Data.bTeleportFromLinearAcceleration  = Data.LinearAccelerationThresholdForTeleport  > 0.0f;
		Data.bTeleportFromAngularAcceleration = Data.AngularAccelerationThresholdForTeleport > 0.0f;
		Data.bTeleportFromPositionChange      = Data.PositionChangeThresholdForTeleport      > 0.0f;
		Data.bTeleportFromOrientationChange   = Data.OrientationChangeThresholdForTeleport   > 0.0f;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) < FRigDynamicsObjectVersion::DragSettings)
	{
		// Fields moved to FRigDynamicsSimulationDragSettings. Drain the old bytes so subsequent
		// reads stay aligned; the values are discarded and the new struct keeps its defaults.
		float  LegacyLinearDragMultiplier = 0.0f;
		float  LegacyAngularDragMultiplier = 0.0f;
		FVector LegacyExternalLinearDrag = FVector::ZeroVector;
		FVector LegacyExternalLinearVelocity = FVector::ZeroVector;
		FVector LegacyExternalAngularVelocity = FVector::ZeroVector;
		FVector LegacyExternalTurbulenceVelocity = FVector::ZeroVector;
		Ar << LegacyLinearDragMultiplier;
		Ar << LegacyAngularDragMultiplier;
		Ar << LegacyExternalLinearDrag;
		Ar << LegacyExternalLinearVelocity;
		Ar << LegacyExternalAngularVelocity;
		Ar << LegacyExternalTurbulenceVelocity;
	}
	return Ar;
}

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsSimulationDragSettings& Data)
{
	Ar << Data.LinearDragMultiplier;
	Ar << Data.AngularDragMultiplier;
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
		if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) < FRigDynamicsObjectVersion::RemoveSolverLevelColliders)
		{
			// Legacy: CollisionSpace + solver-level Colliders were removed. Drain the bytes so
			// subsequent fields stay aligned; the values are discarded.
			ERigDynamicsSimulationSpace LegacyCollisionSpace = ERigDynamicsSimulationSpace::Component;
			Ar << LegacyCollisionSpace;
		}
		Ar << Data.SpaceBone;
		if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) < FRigDynamicsObjectVersion::RemoveSolverLevelColliders)
		{
			FRigDynamicsShapeCollection LegacyColliders;
			Ar << LegacyColliders;
		}
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::ResetDetection)
	{
		Ar << Data.PositionThresholdForReset;
		Ar << Data.KinematicSpeedThresholdForReset;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::ResetFlags)
	{
		Ar << Data.bResetFromPosition;
		Ar << Data.bResetFromKinematicSpeed;
	}
	else if (Ar.IsLoading())
	{
		// Pre-ResetFlags the gate was "threshold > 0" - infer the toggle from the loaded value.
		Data.bResetFromPosition       = Data.PositionThresholdForReset       > 0.0f;
		Data.bResetFromKinematicSpeed = Data.KinematicSpeedThresholdForReset > 0.0f;
	}
	return Ar;
}
