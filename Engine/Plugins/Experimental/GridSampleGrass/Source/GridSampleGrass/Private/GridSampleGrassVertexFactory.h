// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components.h"
#include "CoreMinimal.h"
#include "UniformBuffer.h"
#include "VertexFactory.h"

BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FGridSampleGrassVFUniformParameters, )
	SHADER_PARAMETER(FVector4f, ClipmapOriginExtent)	// xy: clipmap origin world cm, z: clipmap extent cm, w: plane Z cm
	SHADER_PARAMETER(FVector4f, BladeParams)			// x: max blade height cm, y: deformation bend reach, z: deformation height loss, w: per-instance tint amount
	SHADER_PARAMETER(FVector4f, ScaleParams)			// xy: instance scale min/max, zw: height scale min/max
	SHADER_PARAMETER(FVector4f, DebugParams)			// x: 1 = override vertex color, yzw: override RGB (LOD ring tint)
END_GLOBAL_SHADER_PARAMETER_STRUCT()
typedef TUniformBufferRef<FGridSampleGrassVFUniformParameters> FGridSampleGrassVFUniformBufferRef;

/** One packed instance record: uint4, written by GridSampleGrassExpand.usf and read as three vertex attributes. */
inline constexpr uint32 GridSampleGrassInstanceRecordBytes = 16;

/** Per-instance data is the 16-byte compute-written record, bound as classic instancing streams: mobile has no manual vertex fetch, so the VS does no SRV reads. */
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
	static void GetPSOPrecacheVertexFetchElements(EVertexInputStreamType VertexInputStreamType, FVertexDeclarationElementList& Elements);

	void SetData(FRHICommandListBase& RHICmdList, const FDataType& InData);
	void SetUniformBuffer(const FGridSampleGrassVFUniformBufferRef& InUniformBuffer) { UniformBuffer = InUniformBuffer; }
	FRHIUniformBuffer* GetUniformBuffer() const { return UniformBuffer; }

	//~ Begin FRenderResource Interface
	virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
	//~ End FRenderResource Interface

private:
	FDataType Data;
	FGridSampleGrassVFUniformBufferRef UniformBuffer;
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
