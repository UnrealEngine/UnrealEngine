// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanAnimatorPerformanceInternal.h"

#include "Features/IModularFeatures.h"
#include "MetaHumanBodyTrackerInterface.h"
#include "MetaHumanFaceTrackerInterface.h"

namespace MetaHumanAnimatorToolsetPrivate
{

bool IsDepthSolveAvailable()
{
	return IModularFeatures::Get().IsModularFeatureAvailable(IFaceTrackerNodeImplFactory::GetModularFeatureName());
}

bool IsBodySolveAvailable()
{
	return IModularFeatures::Get().IsModularFeatureAvailable(IMetaHumanBodyTrackerInterface::GetModularFeatureName());
}

}
