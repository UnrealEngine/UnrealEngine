// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GlobalShader.h"
#include "PixelShaderUtils.h"
#include "ShaderParameterStruct.h"
#include "ShaderCompilerCore.h"

#define UE_API MESHPARTITIONCOMPUTE_API

//~ Plugins/MeshPartition/Shaders/MegaMeshMakeSectionChannels.usf shaders :
class FMegaMesh_DrawUVDomainVS : public FGlobalShader
{
public:
	DECLARE_EXPORTED_GLOBAL_SHADER(FMegaMesh_DrawUVDomainVS, UE_API);
	SHADER_USE_PARAMETER_STRUCT(FMegaMesh_DrawUVDomainVS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint32>, InMeshIndices)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float2>, InMeshUVs)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float>, InMeshChannelMasks)
		SHADER_PARAMETER(FUintVector4, InDrawCall)
		SHADER_PARAMETER(FUintVector4, InChannelsOffset)
		SHADER_PARAMETER(FVector4f, InChannelsMask)
	END_SHADER_PARAMETER_STRUCT()
};

class FMegaMesh_DrawUVDomainPS : public FGlobalShader
{
public:
	DECLARE_EXPORTED_GLOBAL_SHADER(FMegaMesh_DrawUVDomainPS, UE_API);
	SHADER_USE_PARAMETER_STRUCT(FMegaMesh_DrawUVDomainPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

class FMegaMesh_BorderFillCS : public FGlobalShader
{
public:
	DECLARE_EXPORTED_GLOBAL_SHADER(FMegaMesh_BorderFillCS, UE_API);
	SHADER_USE_PARAMETER_STRUCT(FMegaMesh_BorderFillCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(FUintVector2, Resolution)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D<uint>,   Mask)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWSectionTexture)
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& InParameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		OutEnvironment.CompilerFlags.Add(CFLAG_AllowTypedUAVLoads);
	}
};

BEGIN_SHADER_PARAMETER_STRUCT(FMegaMesh_DrawUVDomain_Parameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FMegaMesh_DrawUVDomainVS::FParameters, VS)
	SHADER_PARAMETER_STRUCT_INCLUDE(FMegaMesh_DrawUVDomainPS::FParameters, PS)
END_SHADER_PARAMETER_STRUCT()

#undef UE_API
