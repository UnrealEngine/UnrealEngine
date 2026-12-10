// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RHIDefinitions.h"

#if RHI_RAYTRACING

#include "RHICommandList.h"
#include "RHIResources.h"

class FShaderBindingLayout;
class FViewInfo;

namespace RayTracing
{
	// Get shader resource table desc used for all raytracing shaders which is shared between all shaders in the RTPSO
	RENDERER_API const FShaderBindingLayout* GetShaderBindingLayout(EShaderPlatform ShaderPlatform);

	// Setup the runtime static uniform buffer bindings on the command list if enabled
	RENDERER_API TOptional<FScopedUniformBufferStaticBindings> BindStaticUniformBufferBindings(const FViewInfo& View, FRHIUniformBuffer* SceneUniformBuffer, FRHIUniformBuffer* NaniteRayTracingUniformBuffer, FRHICommandList& RHICmdList);

	// Binds the uniform buffers as static bindings of ShaderBindingLayout for the lifetime of the returned scope; returns an empty scope when ShaderBindingLayout is null
	RENDERER_API TOptional<FScopedUniformBufferStaticBindings> BindStaticUniformBufferBindings(const FShaderBindingLayout* ShaderBindingLayout, FRHIUniformBuffer* ViewUniformBuffer, FRHIUniformBuffer* SceneUniformBuffer, FRHIUniformBuffer* NaniteRayTracingUniformBuffer, FRHIUniformBuffer* LumenHardwareRayTracingUniformBuffer, FRHICommandList& RHICmdList);
}

#endif // RHI_RAYTRACING