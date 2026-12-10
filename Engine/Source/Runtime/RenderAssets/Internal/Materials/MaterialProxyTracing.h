// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RenderTracing.h"

#define UE_API RENDERASSETS_API

#if UE_RENDER_TRACING_ENABLED

class FMaterial;
class FMaterialRenderProxy;
class FMaterialShaderMap;
class FRHIUniformBuffer;
struct FUniformExpressionCache;

namespace RenderTracing
{

UE_API void MaterialRenderProxyCreated(const FMaterialRenderProxy& Proxy);
UE_API void MaterialRenderProxyDestroyed(const FMaterialRenderProxy& Proxy);

// Must be called before the uniform buffers are released. UpdateID is 0 when the invalidation isn't part of a traced material update.
UE_API void MaterialUniformExpressionCacheInvalidated(uint64 UpdateID, const FMaterialRenderProxy& Proxy);

UE_API void MaterialUniformExpressionsEvaluated(
	const FMaterialRenderProxy& Proxy,
	const FMaterial& Material,
	const FMaterialShaderMap& ShaderMap,
	const FRHIUniformBuffer* PreviousUniformBuffer,
	const FRHIUniformBuffer* PreviousUniformBufferVS,
	const FUniformExpressionCache& Cache);

} // namespace RenderTracing

#endif

#undef UE_API
