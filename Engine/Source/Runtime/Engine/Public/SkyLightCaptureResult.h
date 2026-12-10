// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Color.h"
#include "Math/SHMath.h"
#include "Templates/RefCounting.h"

class FSkyTextureCubeResource;

/** One sky capture, shared by the component that requested it and the proxies that render it: written on the render thread by the capture, read there by the proxies. */
class FSkyLightCaptureResult : public FRefCountedObject
{
public:
	ENGINE_API FSkyLightCaptureResult();
	ENGINE_API explicit FSkyLightCaptureResult(int32 CubemapResolution);
	/** Values of their own for a texture another result also holds, as component instance data restores them. */
	ENGINE_API explicit FSkyLightCaptureResult(FSkyTextureCubeResource* InProcessedTexture);
	ENGINE_API virtual ~FSkyLightCaptureResult() override;

	const TRefCountPtr<FSkyTextureCubeResource> ProcessedTexture;
	FSHVectorRGB3 IrradianceEnvironmentMap;
	float AverageBrightness = 1.0f;
};

/** SpecifiedCubemapColorScale of one light: written on the render thread by its source and blend destination captures, read there by its proxies. */
class FSkyLightColorScale : public FRefCountedObject
{
public:
	FLinearColor Value = FLinearColor::White;
};
