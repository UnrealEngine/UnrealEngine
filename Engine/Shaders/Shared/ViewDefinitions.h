// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#define VIEW_DATA_ACCESS_SCENE_UB 0
#define VIEW_DATA_ACCESS_RW 1

// Number of float4 elements in View.SkyIrradianceEnvironmentMap: diffuse SH in [0..6], average brightness in [7].
#define SKY_IRRADIANCE_ENVIRONMENT_MAP_VEC4_COUNT 8
