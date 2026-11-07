// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "LogRenderer.h"
#include "RHIDefinitions.h"
#include "RHIGlobals.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "Shader.h"
#include "ShaderParameterMacros.h"

#include <atomic>

/**
 * Lumen's indirect compute dispatches issued as direct dispatches on web shader platforms.
 *
 * The web GPU API validates every indirect compute dispatch with work of its own (a buffer, a bind group and a validation
 * dispatch per call), which costs far more CPU time than the dispatch itself. With r.Lumen.WebDirectDispatch=1 on a web
 * shader platform, the passes that use AddPass below dispatch an upper bound of groups directly, computed on the CPU from
 * the capacities of the buffers that the pass indexes. Their shaders (LumenWebDirectDispatch.ush, compiled for the web shader
 * compiler only) read the group counts from the indirect arguments the pass would have been dispatched with and return at
 * once from every group at or past them, so each pass does exactly the work of its indirect dispatch. That test compares
 * each component of the group id, so such a pass's UpperBound must not be wrapped.
 *
 * A pass whose shader instead rebuilds its linear group id (GetUnWrappedDispatchGroupId) and tests it against its own work
 * count (the scene direct lighting light tile slots) may use a bound wrapped into Y and Z with
 * FComputeShaderUtils::GetGroupCountWrapped. Its shader does not read WebDirectDispatchArgs, so they are bound but unused.
 *
 * On web shader platforms the arguments are bound whether or not the dispatch is direct (an indirect dispatch never runs a
 * group past its own counts, so the test passes for all of them). On other shader platforms nothing is bound, the shaders do
 * not read the parameters, and every pass is the indirect dispatch it was.
 */
BEGIN_SHADER_PARAMETER_STRUCT(FLumenWebDirectDispatchParameters, )
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, WebDirectDispatchArgs)
	SHADER_PARAMETER(uint32, WebDirectDispatchArgsOffset)
END_SHADER_PARAMETER_STRUCT()

namespace LumenWebDirectDispatch
{
	/** Whether the shaders of ShaderPlatform read FLumenWebDirectDispatchParameters: the web shader platforms, whose shaders are compiled with COMPILER_WGSL. */
	inline bool DoShadersReadArgs(EShaderPlatform ShaderPlatform)
	{
		return IsWebGPUShaderPlatform(ShaderPlatform);
	}

	/** r.Lumen.WebDirectDispatch on a web shader platform (render thread). */
	bool IsEnabled(EShaderPlatform ShaderPlatform);

	/** A group count from a 64 bit CPU bound, saturated so that an oversized bound fails CanDispatchDirect. */
	inline int32 ToGroupCount(uint64 NumGroups)
	{
		return (int32)FMath::Min<uint64>(NumGroups, (uint64)MAX_int32);
	}

	/** Whether a pass dispatches UpperBound groups directly: enabled, and every component in [1, the RHI's group count limit]. */
	inline bool CanDispatchDirect(EShaderPlatform ShaderPlatform, const FIntVector& UpperBound)
	{
		return IsEnabled(ShaderPlatform)
			&& UpperBound.X > 0 && UpperBound.Y > 0 && UpperBound.Z > 0
			&& UpperBound.X <= GRHIMaxDispatchThreadGroupsPerDimension.X
			&& UpperBound.Y <= GRHIMaxDispatchThreadGroupsPerDimension.Y
			&& UpperBound.Z <= GRHIMaxDispatchThreadGroupsPerDimension.Z;
	}

	/** Binds the indirect arguments that the shaders of ShaderPlatform test their groups against; nothing on other platforms. */
	inline void BindArgs(
		FRDGBuilder& GraphBuilder,
		EShaderPlatform ShaderPlatform,
		FLumenWebDirectDispatchParameters& OutParameters,
		FRDGBufferRef IndirectArgs,
		uint32 IndirectArgsOffset)
	{
		if (DoShadersReadArgs(ShaderPlatform))
		{
			OutParameters.WebDirectDispatchArgs = GraphBuilder.CreateSRV(IndirectArgs, PF_R32_UINT);
			OutParameters.WebDirectDispatchArgsOffset = IndirectArgsOffset / sizeof(uint32);
		}
	}

	/**
	 * An indirect dispatch of IndirectArgs at IndirectArgsOffset (FComputeShaderUtils::AddPass). On a web shader platform with
	 * r.Lumen.WebDirectDispatch=1 it is a direct dispatch of UpperBound groups when UpperBound fits the RHI's group count limits.
	 * UpperBound must cover every group that does work in the indirect dispatch: the shader drops the groups past the counts in
	 * the indirect arguments, never the groups below them. A shader may instead test its linear group id against its own work
	 * count, and then UpperBound may be wrapped (see the note at the top of this file).
	 */
	template<typename TShaderClass>
	FRDGPassRef AddPass(
		FRDGBuilder& GraphBuilder,
		FRDGEventName&& PassName,
		ERDGPassFlags PassFlags,
		const TShaderRef<TShaderClass>& ComputeShader,
		typename TShaderClass::FParameters* Parameters,
		FLumenWebDirectDispatchParameters& WebDirectDispatchParameters,
		FRDGBufferRef IndirectArgs,
		uint32 IndirectArgsOffset,
		FIntVector UpperBound)
	{
		const EShaderPlatform ShaderPlatform = ComputeShader.GetShaderMap()->GetShaderPlatform();
		BindArgs(GraphBuilder, ShaderPlatform, WebDirectDispatchParameters, IndirectArgs, IndirectArgsOffset);

		if (CanDispatchDirect(ShaderPlatform, UpperBound))
		{
			checkf(
				 EnumHasAnyFlags(PassFlags, ERDGPassFlags::Compute | ERDGPassFlags::AsyncCompute) &&
				!EnumHasAnyFlags(PassFlags, ERDGPassFlags::Copy | ERDGPassFlags::Raster), TEXT("AddPass only supports 'Compute' or 'AsyncCompute'."));
			FComputeShaderUtils::ValidateIndirectArgsBuffer(IndirectArgs, IndirectArgsOffset);
			ClearUnusedGraphResources(ComputeShader, Parameters, { IndirectArgs });

			return GraphBuilder.AddPass(
				Forward<FRDGEventName>(PassName),
				Parameters,
				PassFlags,
				[Parameters, ComputeShader, IndirectArgs, UpperBound](FRDGAsyncTask, FRHIComputeCommandList& RHICmdList)
				{
					// The pass keeps its indirect args access; the shader reads the counts through WebDirectDispatchArgs
					IndirectArgs->MarkResourceAsUsed();
					FComputeShaderUtils::Dispatch(RHICmdList, ComputeShader, *Parameters, UpperBound);
				});
		}

		if (IsEnabled(ShaderPlatform) && UpperBound.X > 0 && UpperBound.Y > 0 && UpperBound.Z > 0)
		{
			// Enabled, but the bound is past the RHI's group count limits (an unwrapped bound past the limit in X, for
			// example): the pass stays indirect. Logged once per shader so the fallback is visible.
			static std::atomic<bool> bLoggedFallback(false);
			if (!bLoggedFallback.exchange(true))
			{
				UE_LOG(LogRenderer, Log, TEXT("r.Lumen.WebDirectDispatch: %s keeps its indirect dispatch: its bound of %d x %d x %d groups is past the RHI's limits (%d x %d x %d)."),
					PassName.GetTCHAR(), UpperBound.X, UpperBound.Y, UpperBound.Z,
					GRHIMaxDispatchThreadGroupsPerDimension.X, GRHIMaxDispatchThreadGroupsPerDimension.Y, GRHIMaxDispatchThreadGroupsPerDimension.Z);
			}
		}

		return FComputeShaderUtils::AddPass(
			GraphBuilder,
			Forward<FRDGEventName>(PassName),
			PassFlags,
			ComputeShader,
			Parameters,
			IndirectArgs,
			IndirectArgsOffset);
	}

	/** The same, for a pass whose FParameters has SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWebDirectDispatchParameters, WebDirectDispatch). */
	template<typename TShaderClass>
	FRDGPassRef AddPass(
		FRDGBuilder& GraphBuilder,
		FRDGEventName&& PassName,
		ERDGPassFlags PassFlags,
		const TShaderRef<TShaderClass>& ComputeShader,
		typename TShaderClass::FParameters* Parameters,
		FRDGBufferRef IndirectArgs,
		uint32 IndirectArgsOffset,
		FIntVector UpperBound)
	{
		return AddPass(
			GraphBuilder,
			Forward<FRDGEventName>(PassName),
			PassFlags,
			ComputeShader,
			Parameters,
			Parameters->WebDirectDispatch,
			IndirectArgs,
			IndirectArgsOffset,
			UpperBound);
	}
}
