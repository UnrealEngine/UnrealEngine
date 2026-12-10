// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EngineShowFlags.h"
#include "ScreenPass.h"

#define TEST_IMAGE_SHOW_FLAGS(Flag, FixedFlag) \
	FixedFlag(0, Enabled, NSLOCTEXT("UnrealEd", "TestImageSF", "Test Image"), .DefaultOn = EShowFlagInitModes::None)

UE_DECLARE_MODULAR_SHOW_FLAGS(FTestImageShowFlags, TEST_IMAGE_SHOW_FLAGS)
#undef TEST_IMAGE_SHOW_FLAGS

void AddTestImagePass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FScreenPassTexture Output);