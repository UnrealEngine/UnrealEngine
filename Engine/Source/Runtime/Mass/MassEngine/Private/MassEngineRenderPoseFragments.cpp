// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassEngineRenderPoseFragments.h"

#include "Mass/EntityFragments.h"
#include "Mass/EntityView.h"
#include "MassEngineRenderPoseUtils.h"

namespace UE::MassEngine::RenderPose
{

FTransform GetRenderTransform(const FMassEntityView& View)
{
	return GetRenderTransform(View.GetFragmentData<FTransformFragment>(), View.GetFragmentDataPtr<FMassRenderOffsetFragment>());
}

} // UE::MassEngine::RenderPose
