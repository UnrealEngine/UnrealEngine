// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneViewExtensionContext.h"
#include "Engine/Engine.h"

bool FSceneViewExtensionContext::IsStereoSupported() const
{
	return bStereoEnabled && GEngine && GEngine->IsStereoscopic3D(Viewport);
}
