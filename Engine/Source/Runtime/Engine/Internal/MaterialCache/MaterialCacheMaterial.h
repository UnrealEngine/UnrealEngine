// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RHIShaderPlatform.h"

#define UE_API ENGINE_API

class UMaterialExpression;
struct FPrimitiveSceneProxyDesc;

#if WITH_EDITOR
/** Adds the UV channels Expression reads to UVChannelsUsedMask, and returns whether it reads vertex data other than UVs. */
UE_API bool MaterialCacheIsExpressionNonUVDerived(const UMaterialExpression* Expression, uint64& UVChannelsUsedMask);
#endif

UE_API bool DoesAnyMaterialAutoBindMaterialCacheField(const FPrimitiveSceneProxyDesc& ProxyDesc);

#undef UE_API
