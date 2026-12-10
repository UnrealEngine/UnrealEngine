// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "DebugViewModeHelpers.h"
#include "HAL/Platform.h"
#include "GBufferInfo.h"
#include "RHIDefinitions.h"
#include "UObject/NameTypes.h"

#if WITH_DEBUG_VIEW_MODES

/** Every base pass shader type a permutation can resolve to on TargetPlatform, empty if it has none. A
 *  material compiles at most one of them, so the caller takes whichever its shader map holds. */
RENDERER_API void GetBasePassShaderTypeNamesForPolicy(EShaderPlatform TargetPlatform, FName LightMapPolicyName, int32 MobileLocalLightSetting, EShaderFrequency Frequency, TArray<FName>& OutNames, EGBufferLayout GBufferLayout = GBL_Default);

/** The first of those names, or NAME_None. For callers that only need to know a permutation exists. */
RENDERER_API FName GetBasePassShaderTypeNameForPolicy(EShaderPlatform TargetPlatform, FName LightMapPolicyName, int32 MobileLocalLightSetting, EShaderFrequency Frequency, EGBufferLayout GBufferLayout = GBL_Default);

/** The light map policies with a base pass shader on TargetPlatform, named as the shader type macros
 *  spell them, for instance FNoLightMapPolicy. */
RENDERER_API void GetBasePassLightMapPolicies(EShaderPlatform TargetPlatform, TArray<FName>& OutPolicyNames);

/** The policy name for an ELightMapPolicyType, taken as an int because that enum is Renderer-private.
 *  For the render path, which resolves a policy while drawing and then has to name it. */
RENDERER_API FName GetBasePassLightMapPolicyNameForType(int32 LightMapPolicyType);

#endif // WITH_DEBUG_VIEW_MODES
