// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Components/SceneCaptureComponent2D.h"

namespace UE
{
	namespace Composite
	{
		/** Configure scene captures for compositing (main view, raytracing, post-process settings, etc.) */
		void ConfigureSceneCapture(USceneCaptureComponent2D& InComponent, const ESceneCapturePrimitiveRenderMode InPrimitiveRenderMode);
	}
}
