// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraDecalInstancesShader.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "HAL/IConsoleManager.h"
#include "ShaderPlatformCachedIniValue.h"

static TAutoConsoleVariable<int32> CVarNiagaraDecalMobileGPUInstances(
	TEXT("fx.Niagara.DecalRenderer.MobileGPUInstances"),
	0,
	TEXT("Whether mobile platforms write Niagara decal instances from compute, as SM5 class platforms always do.\n")
	TEXT("0: CPU emitters build their decal instances on the CPU and GPU emitters draw no decals (default).\n")
	TEXT("1: all emitters write their decal instances from compute, GPU emitters draw decals.\n")
	TEXT("Not tested on all mobile platforms yet."),
	ECVF_ReadOnly | ECVF_RenderThreadSafe);

bool FNiagaraDecalInstancesCS::IsSupported(const EShaderPlatform InPlatform)
{
	if (IsFeatureLevelSupported(InPlatform, ERHIFeatureLevel::SM5))
	{
		return true;
	}

	static FShaderPlatformCachedIniValue<int32> MobileGPUInstances(TEXT("fx.Niagara.DecalRenderer.MobileGPUInstances"));
	return MobileGPUInstances.Get(InPlatform) != 0;
}

bool FNiagaraDecalInstancesCS::ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
{
	return IsSupported(Parameters.Platform);
}

void FNiagaraDecalInstancesCS::ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
{
	FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

	OutEnvironment.SetDefine(TEXT("VF_SUPPORTS_PRIMITIVE_SCENE_DATA"), 1);
	OutEnvironment.SetDefine(TEXT("THREAD_GROUP_SIZE"), ThreadGroupSize);
}

IMPLEMENT_GLOBAL_SHADER(FNiagaraDecalInstancesCS, "/Plugin/FX/Niagara/Private/NiagaraDecalInstances.usf", "WriteDecalInstancesCS", SF_Compute);
