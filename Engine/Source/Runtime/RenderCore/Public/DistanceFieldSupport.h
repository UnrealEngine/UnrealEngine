// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RHIShaderPlatform.h"

#define UE_API RENDERCORE_API

UE_API bool DoesPlatformSupportDistanceFields(const FStaticShaderPlatform Platform);

/** False when the project settings that enable mesh distance fields are off or not registered. */
UE_API bool DoesProjectSupportDistanceFields();

#undef UE_API
