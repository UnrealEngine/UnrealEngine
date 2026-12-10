// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
