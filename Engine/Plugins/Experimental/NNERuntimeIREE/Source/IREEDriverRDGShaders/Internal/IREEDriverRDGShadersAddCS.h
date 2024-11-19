// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GlobalShader.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterUtils.h"

namespace UE::IREEDriverRDGShaders::Internal
{

class IREEDRIVERRDGSHADERS_API FAddCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FAddCS);
    SHADER_USE_PARAMETER_STRUCT(FAddCS, FGlobalShader)

public:

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(int32, Size)
        SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer, A)
        SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer, B)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer, Result)
    END_SHADER_PARAMETER_STRUCT()

    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& InParameters, FShaderCompilerEnvironment& OutEnvironment);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters);
};

} // namespace UE::IREEDriverRDGShaders::Private