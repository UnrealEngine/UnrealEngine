// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Camera/CameraTypes.h"

class APlayerController;

namespace UE::SceneCaptureToolset
{
	/** Returns a player controller's current camera view. */
	using FPlayerViewReader = FMinimalViewInfo (*)(const APlayerController&);

	/** Overrides how USceneCaptureToolset::ListViews reads player camera views. Game thread only. */
	SCENECAPTURETOOLSET_API void SetPlayerViewReader(FPlayerViewReader InReader);
}
