// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RHIShaderPlatform.h"

class UMaterialExpression;
struct FPrimitiveSceneProxyDesc;

ENGINE_API bool MaterialCacheIsExpressionNonUVDerived(const UMaterialExpression* Expression, uint64& UVChannelsUsedMask);

ENGINE_API bool DoesAnyMaterialAutoBindMaterialCacheField(const FPrimitiveSceneProxyDesc& ProxyDesc);
