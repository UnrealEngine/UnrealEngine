// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components.h"
#include "CoreMinimal.h"
#include "UniformBuffer.h"
#include "VertexFactory.h"

BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FGridSampleGrassVFUniformParameters, )
	SHADER_PARAMETER(FVector4f, ClipmapOriginExtent)	// xy: clipmap origin world cm, z: clipmap extent cm, w: plane Z cm, 0 on height fields
	SHADER_PARAMETER(FVector4f, BladeParams)			// x: max blade height cm, y: deformation bend reach, z: deformation height loss, w: per-instance tint amount
	SHADER_PARAMETER(FVector4f, ScaleParams)			// xy: instance scale min/max, zw: height scale min/max
	SHADER_PARAMETER(FVector4f, DebugParams)			// x: 1 = override vertex color, yzw: override RGB (LOD ring tint)
END_GLOBAL_SHADER_PARAMETER_STRUCT()
typedef TUniformBufferRef<FGridSampleGrassVFUniformParameters> FGridSampleGrassVFUniformBufferRef;

/** Packed uint4: XY, variation, deformation, and root Z as a float added to the plane Z (0 on planar fields). */
inline constexpr uint32 GridSampleGrassInstanceRecordBytes = 16;

BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FGridSampleGrassManualFetchVFUniformParameters, )
	SHADER_PARAMETER(uint32, InstanceOffset)
	SHADER_PARAMETER(uint32, VertexOffset)
	SHADER_PARAMETER_SRV(Buffer<uint4>, Instances)
	SHADER_PARAMETER_SRV(Buffer<float>, Positions)
	SHADER_PARAMETER_SRV(Buffer<uint>, UVs)
	SHADER_PARAMETER_SRV(Buffer<float4>, Normals)
	SHADER_PARAMETER_SRV(Buffer<float4>, Colors)
END_GLOBAL_SHADER_PARAMETER_STRUCT()

/** Mesh and packed instance data, read through vertex streams or manual buffer fetches. */
class FGridSampleGrassVertexFactory : public FVertexFactory
{
	DECLARE_VERTEX_FACTORY_TYPE(FGridSampleGrassVertexFactory);

public:
	explicit FGridSampleGrassVertexFactory(ERHIFeatureLevel::Type InFeatureLevel)
		: FVertexFactory(InFeatureLevel)
	{
	}

	struct FDataType
	{
		FVertexStreamComponent PositionComponent;
		FVertexStreamComponent NormalComponent;
		FVertexStreamComponent ColorComponent;
		FVertexStreamComponent TexCoordComponent;
		/** Stream 16 bytes/instance; see GridSampleGrassExpand.usf for the record layout. */
		const FVertexBuffer* InstanceBuffer = nullptr;
		/** Byte offset for this bin's records: indirect draws cannot use a non-zero base instance (GLES reserves the field), so it lives here instead. */
		uint32 InstanceStreamOffset = 0;
	};

	static bool ShouldCompilePermutation(const FVertexFactoryShaderPermutationParameters& Parameters);
	static void ModifyCompilationEnvironment(const FVertexFactoryShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment);
	static bool UsesManualVertexFetch(EShaderPlatform Platform);
	static void GetPSOPrecacheVertexFetchElements(EShaderPlatform ShaderPlatform, EVertexInputStreamType VertexInputStreamType, FVertexDeclarationElementList& Elements);

	void SetData(FRHICommandListBase& RHICmdList, const FDataType& InData);
	void SetUniformBuffer(const FGridSampleGrassVFUniformBufferRef& InUniformBuffer) { UniformBuffer = InUniformBuffer; }
	FRHIUniformBuffer* GetUniformBuffer() const { return UniformBuffer; }
	void SetFetchUniformBuffer(const TUniformBufferRef<FGridSampleGrassManualFetchVFUniformParameters>& InBuffer) { FetchUniformBuffer = InBuffer; }
	FRHIUniformBuffer* GetFetchUniformBuffer() const { return FetchUniformBuffer; }

	//~ Begin FRenderResource Interface
	virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
	//~ End FRenderResource Interface

private:
	FDataType Data;
	FGridSampleGrassVFUniformBufferRef UniformBuffer;
	TUniformBufferRef<FGridSampleGrassManualFetchVFUniformParameters> FetchUniformBuffer;
};

/** Cards share the instance layout, but their normal and vertex color are procedural constants. */
class FGridSampleGrassImpostorVertexFactory : public FGridSampleGrassVertexFactory
{
	DECLARE_VERTEX_FACTORY_TYPE(FGridSampleGrassImpostorVertexFactory);

public:
	explicit FGridSampleGrassImpostorVertexFactory(ERHIFeatureLevel::Type InFeatureLevel)
		: FGridSampleGrassVertexFactory(InFeatureLevel)
	{
	}

	static bool ShouldCompilePermutation(const FVertexFactoryShaderPermutationParameters& Parameters);
	static void ModifyCompilationEnvironment(const FVertexFactoryShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment);
};
