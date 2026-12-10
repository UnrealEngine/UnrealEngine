// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneViewExtensionContext.h"
#include "Engine/Engine.h"

bool FSceneViewExtensionContext::IsStereoSupported() const
{
	return bStereoEnabled && GEngine && GEngine->IsStereoscopic3D(Viewport);
}
