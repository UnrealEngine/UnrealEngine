// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Math/Rotator.h"

/**
 * Feeds the lighting tool the current camera state so it can drive camera-relative light-rig tracking from
 * its own tick. Plain C++ interface (not a UINTERFACE) so FEditorViewportClient subclasses can implement it.
 */
class ICharacterLightingCameraProvider
{
public:
	virtual ~ICharacterLightingCameraProvider() = default;

	/** Camera state the lighting tool pulls each tick to keep the light rig camera-relative. */
	struct FCameraInfo
	{
		/** World-space camera rotation (orbit-mode-aware; the provider performs the orbit/perspective extraction). */
		FRotator WorldCameraRotation = FRotator::ZeroRotator;

		/** False during initial framing (transient transform); tracking suspends + re-baselines until settled. */
		bool bIsViewportSettled = false;
	};

	/** Returns the current camera state. bIsViewportSettled is false while the camera is unavailable / still framing, which suspends tracking. */
	virtual FCameraInfo GetLightingCameraInfo() const = 0;
};
