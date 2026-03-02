// Copyright Epic Games, Inc. All Rights Reserved.

#include "Graph/InputPoseImpl_ValueBundle.h"

#include "EvaluationVM/Tasks/PushPose.h"
#include "TraitInterfaces/IEvaluate.h"

namespace UE::UAF
{

const FAnimNextGraphLODPose* FValueBundleImpl_ValueBundle::GetLODPose() const
{
	return &Pose;
}

const FValueBundleHeap* FValueBundleImpl_ValueBundle::GetValueBundle() const
{
	return &ValueBundle;
}

}
