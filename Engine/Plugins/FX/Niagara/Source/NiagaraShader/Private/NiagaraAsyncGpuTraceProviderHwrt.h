// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraAsyncGpuTraceProvider.h"
#include "ShaderParameterMacros.h"

class FViewUniformShaderParameters;

#if RHI_RAYTRACING

class FNiagaraAsyncGpuTraceProviderHwrt : public FNiagaraAsyncGpuTraceProvider
{
public:
	static const EProviderType Type;

	FNiagaraAsyncGpuTraceProviderHwrt(EShaderPlatform InShaderPlatform, FNiagaraGpuComputeDispatchInterface* Dispatcher);

	static bool IsSupported();
	virtual void PostRenderOpaque(FRDGBuilder& GraphBuilder, TConstStridedView<FSceneView> Views, TRDGUniformBufferRef<FSceneUniformParameters> SceneUniformBuffer, FCollisionGroupHashMap* CollisionGroupHash) override;
	virtual bool IsAvailable() const override;
	virtual void IssueTraces(FRDGBuilder& GraphBuilder, const FDispatchRequest& Request, TRDGUniformBufferRef<FSceneUniformParameters> SceneUniformBuffer, FCollisionGroupHashMap* CollisionGroupHash, const FFXRayTracingSceneParameters& RayTracingScene) override;
	virtual void Reset() override;
	virtual EProviderType GetType() const override { return Type; }

private:
	FRayTracingPipelineState* RayTracingPipelineState = nullptr;
	FShaderBindingTableRHIRef RayTracingSBT;
	TUniformBufferRef<FViewUniformShaderParameters> ViewUniformBuffer;
};

#endif
