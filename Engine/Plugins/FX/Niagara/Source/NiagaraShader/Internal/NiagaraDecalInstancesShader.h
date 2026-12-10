// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GlobalShader.h"
#include "GPUSceneWriter.h"
#include "RenderGraphResources.h"
#include "ShaderParameterStruct.h"

/** Writes the instances of a Niagara decal primitive into GPUScene from particle data. */
class FNiagaraDecalInstancesCS : public FGlobalShader
{
	DECLARE_EXPORTED_GLOBAL_SHADER(FNiagaraDecalInstancesCS, NIAGARASHADER_API);
	SHADER_USE_PARAMETER_STRUCT(FNiagaraDecalInstancesCS, FGlobalShader);

	static constexpr uint32 ThreadGroupSize = 64;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, NIAGARASHADER_API)
#if ENABLE_SCENE_DATA_DX11_UB_ERROR_WORKAROUND
		SHADER_PARAMETER_STRUCT_INCLUDE(FGPUSceneWriterParameters, GPUSceneWriterParameters)
#else
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FGPUSceneWriterUniformParameters, GPUSceneWriterUB)
#endif
		SHADER_PARAMETER(uint32,			PrimitiveId)
		SHADER_PARAMETER(uint32,			InstanceSceneDataOffset)
		SHADER_PARAMETER(uint32,			PackedInstanceSceneDataFlags)
		SHADER_PARAMETER(uint32,			NumInstances)

		SHADER_PARAMETER(uint32,			ParticleCpuCount)
		SHADER_PARAMETER(uint32,			FirstParticle)
		SHADER_PARAMETER(uint32,			ParticleGpuCountOffset)
		SHADER_PARAMETER_SRV(Buffer<uint>,	ParticleCountBuffer)

		SHADER_PARAMETER(uint32,			UseIDToIndexTable)
		SHADER_PARAMETER(uint32,			NumParticleIDs)
		SHADER_PARAMETER_SRV(Buffer<int>,	ParticleIDToIndexTable)

		SHADER_PARAMETER(uint32,			ParticleFloatDataStride)
		SHADER_PARAMETER(uint32,			ParticleIntDataStride)
		SHADER_PARAMETER_SRV(Buffer<float>,	ParticleFloatData)
		SHADER_PARAMETER_SRV(Buffer<float>,	ParticleHalfData)
		SHADER_PARAMETER_SRV(Buffer<int>,	ParticleIntData)

		SHADER_PARAMETER(int32,				PositionComponentOffset)
		SHADER_PARAMETER(int32,				OrientationComponentOffset)
		SHADER_PARAMETER(int32,				SizeComponentOffset)
		SHADER_PARAMETER(int32,				ColorComponentOffset)
		SHADER_PARAMETER(int32,				FadeComponentOffset)
		SHADER_PARAMETER(int32,				VisibleComponentOffset)
		SHADER_PARAMETER(int32,				VisibilityTagComponentOffset)

		SHADER_PARAMETER(FVector3f,			DefaultPosition)
		SHADER_PARAMETER(FVector4f,			DefaultOrientation)
		SHADER_PARAMETER(FVector3f,			DefaultSize)
		SHADER_PARAMETER(FVector4f,			DefaultColor)
		SHADER_PARAMETER(float,				DefaultFade)
		SHADER_PARAMETER(int32,				DefaultVisible)
		SHADER_PARAMETER(int32,				DefaultVisibilityTag)
		SHADER_PARAMETER(int32,				RendererVisibility)

		SHADER_PARAMETER(FVector3f,			SimToWorldTranslation)
		SHADER_PARAMETER(FVector4f,			SimToWorldRotation)
		SHADER_PARAMETER(FVector3f,			SimToWorldScale)
		SHADER_PARAMETER(FVector3f,			SimulationLWCTile)

		SHADER_PARAMETER(float,				FadeTimeSeconds)
		SHADER_PARAMETER(float,				FadeScreenSize)
	END_SHADER_PARAMETER_STRUCT()

	/** SM5 platforms, and mobile platforms with fx.Niagara.DecalRenderer.MobileGPUInstances. */
	NIAGARASHADER_API static bool IsSupported(const EShaderPlatform InPlatform);

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters);
	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment);
};
