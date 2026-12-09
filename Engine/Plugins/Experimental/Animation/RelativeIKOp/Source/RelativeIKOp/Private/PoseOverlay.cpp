// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PoseOverlay.h"

FPoseOverlay::FPoseOverlay()
	: Pose(nullptr)
{}

void FPoseOverlay::Reset(const TArray<FTransform>& InPose)
{
	Pose = &InPose;
	PoseUpdate.Reset();
}

const FTransform& FPoseOverlay::operator[](int32 Index) const
{
	const FTransform* Tfm = PoseUpdate.Find(Index);
	if (!Tfm)
	{
		return (*Pose)[Index];
	}
	return *Tfm;
}

FTransform& FPoseOverlay::OverlayTransform(int32 Index)
{
	FTransform* Tfm = PoseUpdate.Find(Index);
	if (!Tfm)
	{
		Tfm = &PoseUpdate.Add(Index, (*Pose)[Index]);
	}
	return *Tfm;
}

const TArray<FTransform>& FPoseOverlay::GetBasePose() const
{
	return *Pose;
}

bool FPoseOverlay::IsValidIndex(int32 Index) const
{
	return Pose->IsValidIndex(Index);
}

void FPoseOverlay::ApplyOverlayTranslation(const FVector& Delta, const TBitArray<>& MatchBones)
{
	for (TPair<int32, FTransform>& PosePair : PoseUpdate)
	{
		if (!MatchBones[PosePair.Key])
		{
			continue;
		}
			
		PosePair.Value.AddToTranslation(Delta);
	}
}
