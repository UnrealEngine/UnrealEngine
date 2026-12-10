// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	EditorPrimitivesRendering
=============================================================================*/

#include "EditorPrimitivesRendering.h"
#include "BasePassRendering.h"
#include "Engine/EngineTypes.h"
#include "GBufferInfo.h"
#include "GPUProfiler.h"
#include "LogRenderer.h"
#include "HAL/Platform.h"
#include "LightMapRendering.h"
#include "MaterialDomain.h"
#include "MaterialShared.h"
#include "Materials/MaterialRenderProxy.h"
#include "MeshBatch.h"
#include "MeshPassProcessor.h"
#include "MeshPassProcessor.inl"
#include "MobileBasePassRendering.h"
#include "PrimitiveSceneProxy.h"
#include "RHI.h"
#include "SceneUtils.h"
#include "SceneView.h"
#include "Shader.h"
#include "VertexFactory.h"
#include "TranslucentPassResource.h"
#include "ScenePrivate.h"


DEFINE_GPU_STAT(EditorPrimitives);

/**
 * Translucent editor primitives are drawn into the authoring overlay, which stores premultiplied color and coverage.
 * Keeps the material's color blending, but accumulates coverage in alpha (A' = SrcA + A * (1 - SrcA)).
 * Returns nullptr for unsupported blend modes.
 */
static FRHIBlendState* GetEditorTranslucentOverlayBlendState(const FMaterial& Material, EShadingPath ShadingPath)
{
	FRHIBlendState* PremultipliedBlendState = TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
	FRHIBlendState* HoldoutBlendState = TStaticBlendState<CW_RGBA, BO_Add, BF_Zero, BF_InverseSourceAlpha, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();

	const bool bMobile = ShadingPath == EShadingPath::Mobile;
	const EBlendMode BlendMode = Material.GetBlendMode();

	if (Material.IsDualBlendingEnabled() || BlendMode == BLEND_Modulate)
	{
		return nullptr;
	}

	if (Material.IsSubstrateMaterial())
	{
		if (BlendMode == BLEND_AlphaHoldout)
		{
			return HoldoutBlendState;
		}

		// Mobile always uses colored transmittance blending for these. Deferred falls back to premultiplied alpha with grey transmittance.
		return (bMobile && BlendMode == BLEND_TranslucentColoredTransmittance) ? nullptr : PremultipliedBlendState;
	}

	if (Material.GetShadingModels().HasShadingModel(MSM_ThinTranslucent))
	{
		return bMobile ? nullptr : PremultipliedBlendState;
	}

	switch (BlendMode)
	{
	case BLEND_Translucent:
	case BLEND_TranslucentColoredTransmittance:
		if (bMobile && Material.ShouldWriteOnlyAlpha())
		{
			return nullptr;
		}
		return TStaticBlendState<CW_RGBA, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();

	case BLEND_Additive:
		return TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_One, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();

	case BLEND_AlphaComposite:
		return PremultipliedBlendState;

	case BLEND_AlphaHoldout:
		return HoldoutBlendState;

	default:
		return nullptr;
	}
}

/**
 * Applies GetEditorTranslucentOverlayBlendState and restores the pass depth stencil state, which the translucent render state may have
 * replaced with one writing stencil bits (responsive AA, distortion), clobbering the editor primitive stencil flags.
 * The material's disabled depth test is kept: the translucent editor primitive passes don't write depth or stencil.
 * Returns false if the material's blend mode isn't supported.
 */
static bool SetEditorTranslucentOverlayRenderState(FMeshPassProcessorRenderState& DrawRenderState, const FMeshPassProcessorRenderState& PassDrawRenderState, const FMaterial& Material, EShadingPath ShadingPath)
{
	if (Material.ShouldDisableDepthTest())
	{
		DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_Always>::GetRHI());
	}
	else
	{
		DrawRenderState.SetDepthStencilState(PassDrawRenderState.GetDepthStencilState());
	}
	DrawRenderState.SetStencilRef(PassDrawRenderState.GetStencilRef());

	FRHIBlendState* BlendState = GetEditorTranslucentOverlayBlendState(Material, ShadingPath);
	ensureMsgf(BlendState, TEXT("Translucent editor primitive material uses a blend mode that can't be composited as an editor primitive."));
	if (!BlendState)
	{
		return false;
	}

	DrawRenderState.SetBlendState(BlendState);
	return true;
}

FEditorPrimitivesBasePassMeshProcessor::FEditorPrimitivesBasePassMeshProcessor(const FScene* Scene, ERHIFeatureLevel::Type InFeatureLevel, const FSceneView* InViewIfDynamicMeshCommand, const FMeshPassProcessorRenderState& InDrawRenderState, bool bInTranslucentBasePass, FMeshPassDrawListContext* InDrawListContext) 
	: FMeshPassProcessor(EMeshPass::Num, Scene, InFeatureLevel, InViewIfDynamicMeshCommand, InDrawListContext)
	, PassDrawRenderState(InDrawRenderState)
	, bTranslucentBasePass(bInTranslucentBasePass)
{}

void FEditorPrimitivesBasePassMeshProcessor::AddMeshBatch(const FMeshBatch& RESTRICT MeshBatch, uint64 BatchElementMask, const FPrimitiveSceneProxy* RESTRICT PrimitiveSceneProxy, int32 StaticMeshId)
{
	if (MeshBatch.bUseForMaterial)
	{
		const FMaterialRenderProxy* MaterialRenderProxy = MeshBatch.MaterialRenderProxy;
		while (MaterialRenderProxy)
		{
			const FMaterial* Material = MaterialRenderProxy->GetMaterialNoFallback(FeatureLevel);
			if (Material && Material->GetRenderingThreadShaderMap())
			{
				if (TryAddMeshBatch(MeshBatch, BatchElementMask, PrimitiveSceneProxy, StaticMeshId, *MaterialRenderProxy, *Material))
				{
					break;
				}
			}

			MaterialRenderProxy = MaterialRenderProxy->GetFallback(FeatureLevel);
		}
	}
}

bool FEditorPrimitivesBasePassMeshProcessor::TryAddMeshBatch(const FMeshBatch& RESTRICT MeshBatch, uint64 BatchElementMask, const FPrimitiveSceneProxy* RESTRICT PrimitiveSceneProxy, int32 StaticMeshId, const FMaterialRenderProxy& MaterialRenderProxy, const FMaterial& Material)
{
	const bool bIsTranslucent = IsTranslucentBlendMode(Material);

	bool bResult = true;
	if (bIsTranslucent == bTranslucentBasePass
		&& (!PrimitiveSceneProxy || PrimitiveSceneProxy->ShouldRenderInMainPass())
		&& ShouldIncludeDomainInMeshPass(Material.GetMaterialDomain()))
	{
		if (GetFeatureLevelShadingPath(FeatureLevel) == EShadingPath::Mobile)
		{
			bResult = ProcessMobileShadingPath(MeshBatch, BatchElementMask, Material, MaterialRenderProxy, PrimitiveSceneProxy, StaticMeshId);
		}
		else
		{
			bResult = ProcessDeferredShadingPath(MeshBatch, BatchElementMask, Material, MaterialRenderProxy, PrimitiveSceneProxy, StaticMeshId);
		}
	}
	return bResult;
}

bool FEditorPrimitivesBasePassMeshProcessor::ProcessDeferredShadingPath(const FMeshBatch& MeshBatch, uint64 BatchElementMask, const FMaterial& Material, const FMaterialRenderProxy& MaterialRenderProxy, const FPrimitiveSceneProxy* PrimitiveSceneProxy, int32 StaticMeshId)
{
	FUniformLightMapPolicy NoLightmapPolicy(LMP_NO_LIGHTMAP);
	typedef FUniformLightMapPolicy LightMapPolicyType;

	const FVertexFactory* VertexFactory = MeshBatch.VertexFactory;

	TMeshProcessorShaders<
		TBasePassVertexShaderPolicyParamType<LightMapPolicyType>,
		TBasePassPixelShaderPolicyParamType<LightMapPolicyType>> BasePassShaders;

	if (!GetBasePassShaders<LightMapPolicyType>(
		Material,
		VertexFactory->GetType(),
		NoLightmapPolicy,
		FeatureLevel,
		false, // 128bit
		false, // bIsDebug
		GBL_Default,
		nullptr, // Mesh Shader
		&BasePassShaders.VertexShader,
		&BasePassShaders.PixelShader
		))
	{
		return false;
	}

	FMeshPassProcessorRenderState DrawRenderState(PassDrawRenderState);

	if (bTranslucentBasePass)
	{
		extern void SetTranslucentRenderState(FMeshPassProcessorRenderState& DrawRenderState, const FMaterial& Material, const EShaderPlatform Platform, ETranslucencyPass::Type InTranslucencyPassType, bool bAVBOIT);
		SetTranslucentRenderState(DrawRenderState, Material, Scene->GetShaderPlatform(), ETranslucencyPass::TPT_TranslucencyStandard, false /*bAVBOIT: editor primitives composite conventionally*/);

		if (!SetEditorTranslucentOverlayRenderState(DrawRenderState, PassDrawRenderState, Material, EShadingPath::Deferred))
		{
			return true;
		}
	}

	const FMeshDrawingPolicyOverrideSettings OverrideSettings = ComputeMeshOverrideSettings(MeshBatch);
	ERasterizerFillMode MeshFillMode = ComputeMeshFillMode(Material, OverrideSettings);
	ERasterizerCullMode MeshCullMode = ComputeMeshCullMode(Material, OverrideSettings);
	
	TBasePassShaderElementData<LightMapPolicyType> ShaderElementData(nullptr);
	ShaderElementData.InitializeMeshMaterialData(ViewIfDynamicMeshCommand, PrimitiveSceneProxy, MeshBatch, StaticMeshId, false);

	const FMeshDrawCommandSortKey SortKey = CalculateMeshStaticSortKey(BasePassShaders.VertexShader, BasePassShaders.PixelShader);

	BuildMeshDrawCommands(
		MeshBatch,
		BatchElementMask,
		PrimitiveSceneProxy,
		MaterialRenderProxy,
		Material,
		DrawRenderState,
		BasePassShaders,
		MeshFillMode,
		MeshCullMode,
		SortKey,
		EMeshPassFeatures::Default,
		ShaderElementData);

	return true;
}

bool FEditorPrimitivesBasePassMeshProcessor::ProcessMobileShadingPath(const FMeshBatch& MeshBatch, uint64 BatchElementMask, const FMaterial& Material, const FMaterialRenderProxy& MaterialRenderProxy, const FPrimitiveSceneProxy* PrimitiveSceneProxy, int32 StaticMeshId)
{
	FUniformLightMapPolicy NoLightmapPolicy(LMP_NO_LIGHTMAP);
	typedef FUniformLightMapPolicy LightMapPolicyType;

	const FVertexFactory* VertexFactory = MeshBatch.VertexFactory;
	const EMobileLocalLightSetting LocalLightSetting = MobileBasePass::GetLocalLightSetting(Material, ShaderPlatform);

	TMeshProcessorShaders<
		TMobileBasePassVSPolicyParamType<LightMapPolicyType>,
		TMobileBasePassPSPolicyParamType<LightMapPolicyType>> BasePassShaders;
	
	if (!MobileBasePass::GetShaders(
		NoLightmapPolicy,
		LocalLightSetting,
		Material,
		VertexFactory->GetType(),
		BasePassShaders.VertexShader,
		BasePassShaders.PixelShader))
	{
		return false;
	}
	
	FMeshPassProcessorRenderState DrawRenderState(PassDrawRenderState);

	if (bTranslucentBasePass)
	{
		MobileBasePass::SetTranslucentRenderState(DrawRenderState, Material, Material.GetShadingModels());

		if (!SetEditorTranslucentOverlayRenderState(DrawRenderState, PassDrawRenderState, Material, EShadingPath::Mobile))
		{
			return true;
		}
	}

	const FMeshDrawingPolicyOverrideSettings OverrideSettings = ComputeMeshOverrideSettings(MeshBatch);
	ERasterizerFillMode MeshFillMode = ComputeMeshFillMode(Material, OverrideSettings);
	ERasterizerCullMode MeshCullMode = ComputeMeshCullMode(Material, OverrideSettings);
	
	TMobileBasePassShaderElementData<LightMapPolicyType> ShaderElementData(nullptr, false);
	ShaderElementData.InitializeMeshMaterialData(ViewIfDynamicMeshCommand, PrimitiveSceneProxy, MeshBatch, StaticMeshId, false);

	const FMeshDrawCommandSortKey SortKey = CalculateMeshStaticSortKey(BasePassShaders.VertexShader, BasePassShaders.PixelShader);

	BuildMeshDrawCommands(
		MeshBatch,
		BatchElementMask,
		PrimitiveSceneProxy,
		MaterialRenderProxy,
		Material,
		DrawRenderState,
		BasePassShaders,
		MeshFillMode,
		MeshCullMode,
		SortKey,
		EMeshPassFeatures::Default,
		ShaderElementData);

	return true;
}