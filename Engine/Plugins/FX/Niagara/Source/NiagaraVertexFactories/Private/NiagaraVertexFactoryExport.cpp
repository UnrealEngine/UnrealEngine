// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraVertexFactoryExport.h"
#include "SceneTexturesConfig.h"

#if WITH_NIAGARA_RENDERER_READBACK
IMPLEMENT_GLOBAL_SHADER_PARAMETER_STRUCT(FNiagaraVertexFactoryExportParameters, "NiagaraVertexFactoryExportVF");
#endif

static TAutoConsoleVariable<int32> CVarNiagarVertexFactoryExportEnabledMode(
	TEXT("fx.Niagara.VertexFactoryExport.EnabledMode"),
	1,
	TEXT("Determines compilation mode for vertex factory export shader permutations\n")
	TEXT("0 - Disabled on all platforms / targets\n")
	TEXT("1 - Enabled for editor only (default)\n")
	TEXT("2 - Enabled on all platforms / targets"),
	ECVF_ReadOnly | ECVF_RenderThreadSafe
);

FNiagaraVertexFactoryExportCS::FNiagaraVertexFactoryExportCS(const FMeshMaterialShaderType::CompiledShaderInitializerType& Initializer)
	: FMeshMaterialShader(Initializer)
{
	PassUniformBuffer.Bind(Initializer.ParameterMap, FSceneTextureUniformParameters::FTypeInfo::GetStructMetadata()->GetShaderVariableName());

	IsIndirectDraw.Bind(Initializer.ParameterMap, TEXT("IsIndirectDraw"));
	NumInstances.Bind(Initializer.ParameterMap, TEXT("NumInstances"));
	NumVerticesPerInstance.Bind(Initializer.ParameterMap, TEXT("NumVerticesPerInstance"));
	bApplyWPO.Bind(Initializer.ParameterMap, TEXT("bApplyWPO"));
	bWorldSpace.Bind(Initializer.ParameterMap, TEXT("bWorldSpace"));
	SectionInfoOutputOffset.Bind(Initializer.ParameterMap, TEXT("SectionInfoOutputOffset"));
	PrimitiveId.Bind(Initializer.ParameterMap, TEXT("NiagaraVertexFactoryExport_PrimitiveId"));

	VertexStride.Bind(Initializer.ParameterMap, TEXT("VertexStride"));
	VertexPositionOffset.Bind(Initializer.ParameterMap, TEXT("VertexPositionOffset"));
	VertexColorOffset.Bind(Initializer.ParameterMap, TEXT("VertexColorOffset"));
	VertexTangentBasisOffset.Bind(Initializer.ParameterMap, TEXT("VertexTangentBasisOffset"));
	VertexTexCoordOffset.Bind(Initializer.ParameterMap, TEXT("VertexTexCoordOffset"));
	VertexTexCoordNum.Bind(Initializer.ParameterMap, TEXT("VertexTexCoordNum"));
	VertexTexCoordBindings.Bind(Initializer.ParameterMap, TEXT("VertexTexCoordBindings"));
	VertexOutputOffset.Bind(Initializer.ParameterMap, TEXT("VertexOutputOffset"));
	RWVertexData.Bind(Initializer.ParameterMap, TEXT("RWVertexData"));
}

bool FNiagaraVertexFactoryExportCS::IsMeshVertexFactoryType(const FVertexFactoryType* VertexFactoryType)
{
	return VertexFactoryType == FindVertexFactoryType(TEXT("FNiagaraMeshVertexFactory"));
}

bool FNiagaraVertexFactoryExportCS::SupportsVertexFactoryType(const FVertexFactoryType* VertexFactoryType)
{
	return
		IsMeshVertexFactoryType(VertexFactoryType) ||
		VertexFactoryType == FindVertexFactoryType(TEXT("FNiagaraRibbonVertexFactory")) ||
		VertexFactoryType == FindVertexFactoryType(TEXT("FNiagaraSpriteVertexFactory"));
}

bool FNiagaraVertexFactoryExportCS::ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters)
{
#if !WITH_NIAGARA_RENDERER_READBACK
	return false;
#else
	const int32 EnabledMode = CVarNiagarVertexFactoryExportEnabledMode.GetValueOnAnyThread();
	// A project setting bSupportCookedEditor makes HasEditorOnlyData true for every target, so it alone would pull this into game cooks
	const bool bEnabled =
		(EnabledMode == 2) ||
		(EnabledMode == 1 && IsPCPlatform(Parameters.Platform) && EnumHasAllFlags(Parameters.Flags, EShaderPermutationFlags::HasEditorOnlyData));

	if (!bEnabled || !SupportsVertexFactoryType(Parameters.VertexFactoryType))
	{
		return false;
	}

	// The mesh factory reads positions / tangents / uvs from the mesh buffers, which a compute shader can only reach through manual fetch
	return !IsMeshVertexFactoryType(Parameters.VertexFactoryType) || RHISupportsManualVertexFetch(Parameters.Platform);
#endif
}

void FNiagaraVertexFactoryExportCS::ModifyCompilationEnvironment(const FMeshMaterialShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
{
	OutEnvironment.SetDefine(TEXT("THREAD_GROUP_SIZE"), ThreadGroupSize);
	OutEnvironment.SetDefine(TEXT("WITH_NIAGARA_VERTEX_FACTORY_EXPORT"), 1);

	if (IsMeshVertexFactoryType(Parameters.VertexFactoryType))
	{
		// A compute shader has no vertex streams, so manual fetch is mandatory rather than merely preferred
		OutEnvironment.SetDefine(TEXT("MANUAL_VERTEX_FETCH"), 1);
	}
}

IMPLEMENT_MATERIAL_SHADER_TYPE(, FNiagaraVertexFactoryExportCS, TEXT("/Plugin/FX/Niagara/Private/NiagaraVertexFactoryExport.usf"), TEXT("VertexFactoryExportCS"), SF_Compute);
