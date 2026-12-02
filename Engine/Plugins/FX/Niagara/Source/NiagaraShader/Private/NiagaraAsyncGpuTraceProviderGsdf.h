// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GlobalDistanceFieldParameters.h"
#include "NiagaraAsyncGpuTraceProvider.h"

class FViewUniformShaderParameters;

class FNiagaraAsyncGpuTraceProviderGsdf : public FNiagaraAsyncGpuTraceProvider
{
public:
	static const EProviderType Type;

	FNiagaraAsyncGpuTraceProviderGsdf(EShaderPlatform InShaderPlatform, FNiagaraGpuComputeDispatchInterface* Dispatcher);

	static bool IsSupported();
	virtual void PostRenderOpaque(FRDGBuilder& GraphBuilder, TConstStridedView<FSceneView> Views, TRDGUniformBufferRef<FSceneUniformParameters> SceneUniformBuffer, FCollisionGroupHashMap* CollisionGroupHash) override;
	virtual bool IsAvailable() const override;
	virtual void IssueTraces(FRDGBuilder& GraphBuilder, const FDispatchRequest& Request, TRDGUniformBufferRef<FSceneUniformParameters> SceneUniformBuffer, FCollisionGroupHashMap* CollisionGroupHash, const FFXRayTracingSceneParameters& RayTracingScene) override;
	virtual void Reset() override;
	virtual EProviderType GetType() const override { return Type; }

private:
	FGlobalDistanceFieldParameterData m_DistanceFieldData;
	TUniformBufferRef<FViewUniformShaderParameters> m_ViewUniformBuffer;
};
