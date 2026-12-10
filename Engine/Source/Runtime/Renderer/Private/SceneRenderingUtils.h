// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
//#include "SceneManagement.h"
#include "SceneRendering.h"

namespace UE::Renderer::SceneCapture::Private
{
enum class ESetupViewFamilyFlags
{
	None = 0,
	CaptureSceneColor = (1 << 0),
	IsPlanarReflection = (1 << 1),
	OverrideVirtualTextureThrottle = (1 << 2),
	IsReflectionCapture = (1 << 3),
};
ENUM_CLASS_FLAGS(ESetupViewFamilyFlags);

enum class ESceneRendererCreationFlags
{
	None = 0,
	CaptureSceneColor = (1 << 0),
	CameraCut2D = (1 << 1),	// Only valid for 2D captures
	CopyMainViewTemporalSettings2D = (1 << 2), // Only valid for 2D captures
	OverrideVirtualTextureThrottle = (1 << 3),
	IsReflectionCapture = (1 << 4), // Only valid for runtime reflection cube captures
};
ENUM_CLASS_FLAGS(ESceneRendererCreationFlags);
} // namespace UE::Renderer::SceneCapture::Private