// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialProxyTracing.h"

#if UE_RENDER_TRACING_ENABLED

#include "HAL/PlatformTime.h"
#include "MaterialShared.h"
#include "Materials/MaterialRenderProxy.h"
#include "ProfilingDebugging/CallstackTrace.h"
#include "Trace/Trace.inl"

RENDER_TRACE_EVENT_BEGIN(MaterialRenderProxyCreated)
	UE_TRACE_EVENT_FIELD(uint64, MaterialRenderProxyID)
	UE_TRACE_EVENT_FIELD(uint32, MaterialNameID)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MaterialRenderProxyDestroyed)
	UE_TRACE_EVENT_FIELD(uint64, MaterialRenderProxyID)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MaterialUniformExpressionCacheInvalidated)
	UE_TRACE_EVENT_FIELD(uint64, UpdateID)
	UE_TRACE_EVENT_FIELD(uint64, MaterialRenderProxyID)
	UE_TRACE_EVENT_FIELD(int32, SerialNumber)
	UE_TRACE_EVENT_FIELD(uint32, CallstackId)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MaterialUniformBufferReleased)
	UE_TRACE_EVENT_FIELD(uint64, MaterialRenderProxyID)
	UE_TRACE_EVENT_FIELD(uint64, UniformBufferID)
	UE_TRACE_EVENT_FIELD(int32, SerialNumber)
	UE_TRACE_EVENT_FIELD(uint8, FeatureLevel)
	UE_TRACE_EVENT_FIELD(bool, bIsVS)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(MaterialUniformExpressionsEvaluated)
	UE_TRACE_EVENT_FIELD(uint64, MaterialRenderProxyID)
	UE_TRACE_EVENT_FIELD(uint64, MaterialID)
	UE_TRACE_EVENT_FIELD(uint64, PreviousUniformBufferID)
	UE_TRACE_EVENT_FIELD(uint64, PreviousUniformBufferVSID)
	UE_TRACE_EVENT_FIELD(uint64, UniformBufferID)
	UE_TRACE_EVENT_FIELD(uint64, UniformBufferVSID)
	UE_TRACE_EVENT_FIELD(uint64, UniformBufferLayoutID)
	UE_TRACE_EVENT_FIELD(uint64, UniformBufferVSLayoutID)
	UE_TRACE_EVENT_FIELD(uint64, ShaderMapID)
	UE_TRACE_EVENT_FIELD(int32, SerialNumber)
	UE_TRACE_EVENT_FIELD(uint8, FeatureLevel)
	UE_TRACE_EVENT_FIELD(uint32, CallstackId)
UE_TRACE_EVENT_END()

namespace RenderTracing
{

void MaterialRenderProxyCreated(const FMaterialRenderProxy& Proxy)
{
	if (!IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	const uint32 MaterialNameID = InternString(Proxy.GetMaterialName());

	RENDER_TRACE_LOG(MaterialRenderProxyCreated)
		<< RENDER_TRACE_VALUE(MaterialRenderProxyCreated, MaterialRenderProxyID, ToTraceID(&Proxy))
		<< RENDER_TRACE_VALUE(MaterialRenderProxyCreated, MaterialNameID, MaterialNameID);
}

void MaterialRenderProxyDestroyed(const FMaterialRenderProxy& Proxy)
{
	if (!IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	RENDER_TRACE_LOG(MaterialRenderProxyDestroyed)
		<< RENDER_TRACE_VALUE(MaterialRenderProxyDestroyed, MaterialRenderProxyID, ToTraceID(&Proxy));
}

void MaterialUniformExpressionCacheInvalidated(uint64 UpdateID, const FMaterialRenderProxy& Proxy)
{
	if (!IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	const uint64 ProxyID = ToTraceID(&Proxy);
	const int32 SerialNumber = Proxy.GetExpressionCacheSerialNumber();
	// Capturing a new callstack emits a trace event, so do it before reserving this event's space.
	const uint32 CallstackId = CallstackTrace_GetCurrentId();

	RENDER_TRACE_LOG(MaterialUniformExpressionCacheInvalidated)
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionCacheInvalidated, UpdateID, UpdateID)
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionCacheInvalidated, MaterialRenderProxyID, ProxyID)
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionCacheInvalidated, SerialNumber, SerialNumber)
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionCacheInvalidated, CallstackId, CallstackId);

	// Outside the editor every feature level aliases a single cache, so the same buffers are seen repeatedly.
	TArray<const FRHIUniformBuffer*, TInlineAllocator<2 * ERHIFeatureLevel::Num>> ReleasedUniformBuffers;

	auto EmitReleasedUniformBuffer = [&](const FRHIUniformBuffer* UniformBuffer, int32 FeatureLevel, bool bIsVS)
	{
		if (!UniformBuffer || ReleasedUniformBuffers.Contains(UniformBuffer))
		{
			return;
		}

		ReleasedUniformBuffers.Add(UniformBuffer);

		RENDER_TRACE_LOG(MaterialUniformBufferReleased)
			<< RENDER_TRACE_VALUE(MaterialUniformBufferReleased, MaterialRenderProxyID, ProxyID)
			<< RENDER_TRACE_VALUE(MaterialUniformBufferReleased, UniformBufferID, ToTraceID(UniformBuffer))
			<< RENDER_TRACE_VALUE(MaterialUniformBufferReleased, SerialNumber, SerialNumber)
			<< RENDER_TRACE_VALUE(MaterialUniformBufferReleased, FeatureLevel, static_cast<uint8>(FeatureLevel))
			<< RENDER_TRACE_VALUE(MaterialUniformBufferReleased, bIsVS, bIsVS);
	};

	for (int32 FeatureLevel = 0; FeatureLevel < ERHIFeatureLevel::Num; ++FeatureLevel)
	{
		const FUniformExpressionCache& Cache = Proxy.UniformExpressionCache[FeatureLevel];
		EmitReleasedUniformBuffer(Cache.UniformBuffer.GetReference(), FeatureLevel, false);
		EmitReleasedUniformBuffer(Cache.UniformBufferVS.GetReference(), FeatureLevel, true);
	}
}

void MaterialUniformExpressionsEvaluated(
	const FMaterialRenderProxy& Proxy,
	const FMaterial& Material,
	const FMaterialShaderMap& ShaderMap,
	const FRHIUniformBuffer* PreviousUniformBuffer,
	const FRHIUniformBuffer* PreviousUniformBufferVS,
	const FUniformExpressionCache& Cache)
{
	if (!IsEnabled(ERenderTracingChannels::MaterialCache))
	{
		return;
	}

	// Evaluations are frequent, so only capture the callstack when a previous buffer was released, to show why it was replaced.
	const bool bReleasedUniformBuffer =
		(PreviousUniformBuffer && PreviousUniformBuffer != Cache.UniformBuffer.GetReference()) ||
		(PreviousUniformBufferVS && PreviousUniformBufferVS != Cache.UniformBufferVS.GetReference());
	const uint32 CallstackId = bReleasedUniformBuffer ? CallstackTrace_GetCurrentId() : 0;

	RENDER_TRACE_LOG(MaterialUniformExpressionsEvaluated)
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, MaterialRenderProxyID, ToTraceID(&Proxy))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, MaterialID, ToTraceID(&Material))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, PreviousUniformBufferID, ToTraceID(PreviousUniformBuffer))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, PreviousUniformBufferVSID, ToTraceID(PreviousUniformBufferVS))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, UniformBufferID, ToTraceID(Cache.UniformBuffer.GetReference()))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, UniformBufferVSID, ToTraceID(Cache.UniformBufferVS.GetReference()))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, UniformBufferLayoutID, ToTraceID(ShaderMap.GetUniformBufferLayout()))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, UniformBufferVSLayoutID, ToTraceID(ShaderMap.GetUniformBufferLayoutVS()))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, ShaderMapID, ToTraceID(&ShaderMap))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, SerialNumber, Proxy.GetExpressionCacheSerialNumber())
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, FeatureLevel, static_cast<uint8>(Material.GetFeatureLevel()))
		<< RENDER_TRACE_VALUE(MaterialUniformExpressionsEvaluated, CallstackId, CallstackId);
}

} // namespace RenderTracing

#endif
