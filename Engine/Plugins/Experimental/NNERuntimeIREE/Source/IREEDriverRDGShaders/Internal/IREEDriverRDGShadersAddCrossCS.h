// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GlobalShader.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterUtils.h"

namespace UE::IREEDriverRDGShaders::Internal
{

class IREEDRIVERRDGSHADERS_API FAddCrossCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FAddCrossCS);
    SHADER_USE_PARAMETER_STRUCT(FAddCrossCS, FGlobalShader)

public:

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, _resource_var_0_0_)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, _resource_var_0_1_)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, _resource_var_0_2_)
    END_SHADER_PARAMETER_STRUCT()

    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& InParameters, FShaderCompilerEnvironment& OutEnvironment);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters);
};

} // namespace UE::IREEDriverRDGShaders::Private