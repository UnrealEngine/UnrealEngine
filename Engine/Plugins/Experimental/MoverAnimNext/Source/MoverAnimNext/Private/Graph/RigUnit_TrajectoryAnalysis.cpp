// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigUnit_TrajectoryAnalysis.h"

FRigUnit_GetTrajectorySampleAtTime_Execute()
{
	UPoseSearchTrajectoryLibrary::GetTrajectorySampleAtTime(InTrajectory, Time, OutTrajectorySample, bExtrapolate);
}

FRigUnit_GetTrajectoryVelocity_Execute()
{
	UPoseSearchTrajectoryLibrary::GetTrajectoryVelocity(InTrajectory, Time1, Time2, OutVelocity, bExtrapolate);
}

FRigUnit_GetTrajectoryAngularVelocity_Execute()
{
	UPoseSearchTrajectoryLibrary::GetTrajectoryAngularVelocity(InTrajectory, Time1, Time2, OutAngularVelocity, bExtrapolate);
}