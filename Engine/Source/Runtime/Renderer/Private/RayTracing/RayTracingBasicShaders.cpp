// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RayTracing/RayTracingBasicShaders.h"

#if RHI_RAYTRACING

#include "PipelineStateCache.h"
#include "RenderUtils.h"
#include "ShaderParameterStruct.h"
#include "RayTracingDefinitions.h"

IMPLEMENT_GLOBAL_SHADER( FBasicOcclusionMainRGS, "/Engine/Private/RayTracing/RayTracingBuiltInShaders.usf", "OcclusionMainRGS", SF_RayGen);
IMPLEMENT_GLOBAL_SHADER( FBasicIntersectionMainRGS, "/Engine/Private/RayTracing/RayTracingBuiltInShaders.usf", "IntersectionMainRGS", SF_RayGen);
IMPLEMENT_GLOBAL_SHADER( FBasicIntersectionMainCHS, "/Engine/Private/RayTracing/RayTracingBuiltInShaders.usf", "IntersectionMainCHS", SF_RayHitGroup);

FBasicRayTracingPipeline GetBasicRayTracingPipeline(FRHICommandList& RHICmdList, EShaderPlatform ShaderPlatform, const FBasicRayTracingPipelineOptions& Options)
{
	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(ShaderPlatform);

	FRayTracingPipelineStateInitializer PipelineInitializer;
	PipelineInitializer.bAllowOpacityMicromaps = AreOpacityMicromapsEnabled();

	auto OcclusionRGS = ShaderMap->GetShader<FBasicOcclusionMainRGS>();
	auto IntersectionRGS = ShaderMap->GetShader<FBasicIntersectionMainRGS>();

	FRHIRayTracingShader* RayGenShaderTable[] = { OcclusionRGS.GetRayTracingShader(), IntersectionRGS.GetRayTracingShader() };
	PipelineInitializer.SetRayGenShaderTable(RayGenShaderTable);

	FRHIRayTracingShader* ClosestHitShader = Options.ClosestHitShader ? Options.ClosestHitShader : ShaderMap->GetShader<FBasicIntersectionMainCHS>().GetRayTracingShader();
	FRHIRayTracingShader* HitShaderTable[] = { ClosestHitShader };
	PipelineInitializer.SetHitGroupTable(HitShaderTable);

	auto MissShader = ShaderMap->GetShader<FDefaultPayloadMS>();
	FRHIRayTracingShader* MissShaderTable[] = { MissShader.GetRayTracingShader() };
	PipelineInitializer.SetMissShaderTable(MissShaderTable);
		
	FRayTracingShaderBindingTableInitializer SBTInitializer;
	SBTInitializer.Lifetime = Options.SBTLifetime;
	SBTInitializer.ShaderBindingMode = ERayTracingShaderBindingMode::RTPSO;
	SBTInitializer.HitGroupIndexingMode = Options.HitGroupIndexingMode;
	SBTInitializer.NumGeometrySegments = 1;
	SBTInitializer.NumShaderSlotsPerGeometrySegment = RAY_TRACING_NUM_SHADER_SLOTS;
	SBTInitializer.NumMissShaderSlots = 1;
	SBTInitializer.NumCallableShaderSlots = 0;
	SBTInitializer.LocalBindingDataSize = PipelineInitializer.GetMaxLocalBindingDataSize();

	FBasicRayTracingPipeline Result;

	Result.PipelineState = PipelineStateCache::GetAndOrCreateRayTracingPipelineState(RHICmdList, PipelineInitializer);
	Result.SBT = RHICmdList.CreateRayTracingShaderBindingTable(SBTInitializer);
	Result.OcclusionRGS = OcclusionRGS;
	Result.IntersectionRGS = IntersectionRGS;

	return Result;
}

void DispatchBasicOcclusionRays(FRHICommandList& RHICmdList, FRHIShaderResourceView* SceneView, FRHIRayTracingGeometry* Geometry, FRHIShaderResourceView* RayBufferView, FRHIUnorderedAccessView* ResultView, uint32 NumRays)
{
	FBasicRayTracingPipeline RayTracingPipeline = GetBasicRayTracingPipeline(RHICmdList, GMaxRHIShaderPlatform);
	
	RHICmdList.SetDefaultRayTracingHitGroup(RayTracingPipeline.SBT, RayTracingPipeline.PipelineState, 0);
	RHICmdList.SetRayTracingMissShader(RayTracingPipeline.SBT, 0, RayTracingPipeline.PipelineState, 0, 0, nullptr, 0);
	RHICmdList.CommitShaderBindingTable(RayTracingPipeline.SBT);

	DispatchBasicOcclusionRays(RHICmdList, RayTracingPipeline, SceneView, RayBufferView, ResultView, NumRays);
}

void DispatchBasicOcclusionRays(FRHICommandList& RHICmdList, const FBasicRayTracingPipeline& Pipeline, FRHIShaderResourceView* SceneView, FRHIShaderResourceView* RayBufferView, FRHIUnorderedAccessView* ResultView, uint32 NumRays)
{
	FBasicOcclusionMainRGS::FParameters OcclusionParameters;
	OcclusionParameters.TLAS = SceneView;
	OcclusionParameters.Rays = RayBufferView;
	OcclusionParameters.OcclusionOutput = ResultView;

	FRHIBatchedShaderParameters& GlobalResources = RHICmdList.GetScratchShaderParameters();
	SetShaderParameters(GlobalResources, Pipeline.OcclusionRGS, OcclusionParameters);
	RHICmdList.RayTraceDispatch(Pipeline.PipelineState, Pipeline.OcclusionRGS.GetRayTracingShader(), Pipeline.SBT, GlobalResources, NumRays, 1);
}

void DispatchBasicIntersectionRays(FRHICommandList& RHICmdList, FRHIShaderResourceView* SceneView, FRHIRayTracingGeometry* Geometry, FRHIShaderResourceView* RayBufferView, FRHIUnorderedAccessView* ResultView, uint32 NumRays)
{
	FBasicRayTracingPipeline RayTracingPipeline = GetBasicRayTracingPipeline(RHICmdList, GMaxRHIShaderPlatform);
	   
	RHICmdList.SetDefaultRayTracingHitGroup(RayTracingPipeline.SBT, RayTracingPipeline.PipelineState, 0);
	RHICmdList.SetRayTracingMissShader(RayTracingPipeline.SBT, 0, RayTracingPipeline.PipelineState, 0, 0, nullptr, 0);
	RHICmdList.CommitShaderBindingTable(RayTracingPipeline.SBT);

	DispatchBasicIntersectionRays(RHICmdList, RayTracingPipeline, SceneView, RayBufferView, ResultView, NumRays);
}

void DispatchBasicIntersectionRays(FRHICommandList& RHICmdList, const FBasicRayTracingPipeline& Pipeline, FRHIShaderResourceView* SceneView, FRHIShaderResourceView* RayBufferView, FRHIUnorderedAccessView* ResultView, uint32 NumRays)
{
	FBasicIntersectionMainRGS::FParameters IntersectionParameters;
	IntersectionParameters.TLAS = SceneView;
	IntersectionParameters.Rays = RayBufferView;
	IntersectionParameters.IntersectionOutput = ResultView;

	FRHIBatchedShaderParameters& GlobalResources = RHICmdList.GetScratchShaderParameters();
	SetShaderParameters(GlobalResources, Pipeline.IntersectionRGS, IntersectionParameters);
	RHICmdList.RayTraceDispatch(Pipeline.PipelineState, Pipeline.IntersectionRGS.GetRayTracingShader(), Pipeline.SBT, GlobalResources, NumRays, 1);
}

#endif // RHI_RAYTRACING
