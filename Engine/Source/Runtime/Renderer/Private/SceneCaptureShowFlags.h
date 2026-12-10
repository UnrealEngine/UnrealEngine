// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EngineShowFlags.h"

// Scene captures copy editor primitive depth to their depth output even when CopySceneDepth is off
#define SCENE_CAPTURE_SHOW_FLAGS(Flag, FixedFlag) \
	Flag(CopySceneDepth, NSLOCTEXT("UnrealEd", "SceneCaptureCopySceneDepth", "Copy Scene Depth To Scene Capture"))

UE_DECLARE_MODULAR_SHOW_FLAGS(FSceneCaptureShowFlags, SCENE_CAPTURE_SHOW_FLAGS)
#undef SCENE_CAPTURE_SHOW_FLAGS
