// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanAnimatorScriptingPerformanceInternal.h"

#include "Features/IModularFeatures.h"
#include "MetaHumanBodyTrackerInterface.h"
#include "MetaHumanFaceTrackerInterface.h"

namespace UE::MetaHumanAnimatorScripting::Private
{

bool IsDepthSolveAvailable()
{
	return IModularFeatures::Get().IsModularFeatureAvailable(IFaceTrackerNodeImplFactory::GetModularFeatureName());
}

bool IsBodySolveAvailable()
{
	return IModularFeatures::Get().IsModularFeatureAvailable(IMetaHumanBodyTrackerInterface::GetModularFeatureName());
}

bool IsFacialControlName(const FString& ControlName)
{
	return ControlName.StartsWith(TEXT("CTRL_expressions_"))
		&& !ControlName.StartsWith(TEXT("CTRL_expressions_tongue"));
}

bool FrameHasFacialControls(const TMap<FString, float>& AnimationData)
{
	for (const TPair<FString, float>& Control : AnimationData)
	{
		if (IsFacialControlName(Control.Key))
		{
			return true;
		}
	}
	return false;
}

}
