// Copyright Epic Games, Inc. All Rights Reserved.

#include "ElementDrawer.h"

#include "BasePassRendering.h"
#include "DepthCopy.h"
#include "DynamicPrimitiveDrawing.h"
#include "EditorPrimitivesRendering.h"
#include "InstanceCulling/InstanceCullingManager.h"
#include "MeshPassProcessor.inl"
#include "MobileBasePassRendering.h"
#include "PixelShaderUtils.h"
#include "RenderGraphUtils.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"
#include "ScreenPass.h"
#include "StereoRendering.h"
#include "Substrate/Substrate.h"

FElementDrawer::FElementDrawer(FViewInfo& View)
	: DynamicPrimitiveCollector(View.DynamicPrimitiveCollector)
	, FeatureLevel(View.GetFeatureLevel())
{
}

FElementDrawer& FElementDrawer::GetOrCreate(FElementDrawerArray& ElementDrawers, FViewInfo& View)
{
	checkf(!View.GetSnapshotOriginView(), TEXT("Element drawers must be created from the scene renderer's views, not from snapshots."));

	const int32 Index = View.SceneRendererPrimaryViewId;
	check(Index != INDEX_NONE);

	if (Index >= ElementDrawers.Num())
	{
		ElementDrawers.SetNumZeroed(Index + 1);
	}

	FElementDrawer*& ElementDrawer = ElementDrawers[Index];
	if (!ElementDrawer)
	{
		ElementDrawer = View.Allocator.Create<FElementDrawer>(View);
	}
	return *ElementDrawer;
}

FElementDrawer* FElementDrawer::Find(const FElementDrawerArray& ElementDrawers, const FViewInfo& View)
{
	return ElementDrawers.IsValidIndex(View.SceneRendererPrimaryViewId) ? ElementDrawers[View.SceneRendererPrimaryViewId] : nullptr;
}

int32 FElementDrawer::DrawMesh(const FMeshBatch& Mesh)
{
	check(IsInRenderingThread());

	if (!ensure(MeshBatchHasPrimitives(Mesh)) || !ensure(Mesh.DepthPriorityGroup < SDPG_MAX))
	{
		return 0;
	}

	FMeshBatch& NewMesh = Meshes.Add_GetRef(Mesh);
	bHasMeshes[NewMesh.DepthPriorityGroup] = true;

	if (NewMesh.VertexFactory->SupportsGPUScene(FeatureLevel))
	{
		for (FMeshBatchElement& Element : NewMesh.Elements)
		{
			checkf(!Element.PrimitiveUniformBuffer, TEXT("Element drawer meshes fetch primitive data from GPUScene. Use PrimitiveUniformBufferResource for dynamic primitive data."));

			if (const TUniformBuffer<FPrimitiveUniformShaderParameters>* PrimitiveUniformBufferResource = Element.PrimitiveUniformBufferResource)
			{
				Element.PrimitiveIdMode = PrimID_DynamicPrimitiveShaderData;
				DynamicPrimitiveCollector.Add(
					Element.DynamicPrimitiveData,
					*reinterpret_cast<const FPrimitiveUniformShaderParameters*>(PrimitiveUniformBufferResource->GetContents()),
					Element.NumInstances,
					Element.DynamicPrimitiveIndex,
					Element.DynamicPrimitiveInstanceSceneDataOffset);
			}
		}
	}

	NewMesh.MaterialRenderProxy->UpdateUniformExpressionCacheIfNeeded(FeatureLevel);

	return 1;
}

BEGIN_SHADER_PARAMETER_STRUCT(FElementDrawerPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FViewShaderParameters, View)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
	SHADER_PARAMETER_STRUCT_REF(FReflectionCaptureShaderData, ReflectionCapture)
	SHADER_PARAMETER_STRUCT_REF(FMobileReflectionCaptureShaderData, MobileReflectionCaptureData)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FOpaqueBasePassUniformParameters, BasePass)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FTranslucentBasePassUniformParameters, TranslucentBasePass)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FMobileBasePassUniformParameters, MobileBasePass)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FInstanceCullingGlobalUniforms, InstanceCulling)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

namespace
{

/** The opaque and translucent base pass uniform buffers share a static slot, so translucent meshes need their own pass. */
FElementDrawerPassParameters* CreateElementDrawerPassParameters(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FInstanceCullingManager* InstanceCullingManagerForMeshes,
	bool bTranslucent,
	const FScreenPassRenderTarget& Output,
	FRDGTextureRef Depth)
{
	FElementDrawerPassParameters* PassParameters = GraphBuilder.AllocParameters<FElementDrawerPassParameters>();
	PassParameters->View = View.GetShaderParameters();

	if (InstanceCullingManagerForMeshes)
	{
		PassParameters->Scene = View.GetSceneUniforms().GetBuffer(GraphBuilder);
		PassParameters->ReflectionCapture = View.ReflectionCaptureUniformBuffer;
		PassParameters->MobileReflectionCaptureData = View.MobileReflectionCaptureUniformBuffer;
		PassParameters->InstanceCulling = InstanceCullingManagerForMeshes->GetDummyInstanceCullingUniformBuffer();

		if (GetFeatureLevelShadingPath(View.GetFeatureLevel()) != EShadingPath::Deferred)
		{
			PassParameters->MobileBasePass = CreateMobileBasePassUniformBuffer(GraphBuilder, View, EMobileBasePass::Translucent, ESceneTextureSetupMode::None);
		}
		else if (bTranslucent)
		{
			PassParameters->TranslucentBasePass = CreateTranslucentBasePassUniformBuffer(GraphBuilder, nullptr, View, 0);
		}
		else
		{
			PassParameters->BasePass = CreateOpaqueBasePassUniformBuffer(GraphBuilder, View, 0);
		}
	}

	PassParameters->RenderTargets[0] = Output.GetRenderTargetBinding();
	PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(Depth, ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ELoad, FExclusiveDepthStencil::DepthWrite_StencilWrite);
	return PassParameters;
}

FMeshPassProcessorRenderState CreateElementDrawerRenderState(FRHICommandList& RHICmdList, const FIntRect& ViewRect, bool bWriteDepth)
{
	RHICmdList.SetViewport(ViewRect.Min.X, ViewRect.Min.Y, 0.0f, ViewRect.Max.X, ViewRect.Max.Y, 1.0f);

	// The blend state is overridden per element by FBatchedElements, based on the element's blend mode.
	FMeshPassProcessorRenderState DrawRenderState;
	DrawRenderState.SetDepthStencilAccess(FExclusiveDepthStencil::DepthWrite_StencilWrite);
	DrawRenderState.SetBlendState(TStaticBlendState<>::GetRHI());
	DrawRenderState.SetDepthStencilState(bWriteDepth
		? TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI()
		: TStaticDepthStencilState<false, CF_DepthNearOrEqual>::GetRHI());
	return DrawRenderState;
}

void DrawElementDrawerMeshes(
	FRHICommandList& RHICmdList,
	const FViewInfo& View,
	const FMeshPassProcessorRenderState& DrawRenderState,
	const FElementDrawer& ElementDrawer,
	ESceneDepthPriorityGroup DepthPriorityGroup,
	bool bTranslucent)
{
	DrawDynamicMeshPass(View, RHICmdList,
		[&View, &DrawRenderState, &ElementDrawer, DepthPriorityGroup, bTranslucent](FDynamicPassMeshDrawListContext* DynamicMeshPassContext)
	{
		// Only adds the meshes whose blend mode matches bTranslucent.
		FEditorPrimitivesBasePassMeshProcessor PassMeshProcessor(
			View.Family->Scene->GetRenderScene(),
			View.GetFeatureLevel(),
			&View,
			DrawRenderState,
			bTranslucent,
			DynamicMeshPassContext);

		const uint64 DefaultBatchElementMask = ~0ull;

		for (const FMeshBatch& Mesh : ElementDrawer.GetMeshes())
		{
			if (Mesh.DepthPriorityGroup == DepthPriorityGroup)
			{
				PassMeshProcessor.AddMeshBatch(Mesh, DefaultBatchElementMask, nullptr);
			}
		}
	});
}

/** Draws the primitives of one depth priority group. Output's load action becomes ELoad once anything was drawn into it. */
void AddElementDrawerDepthPriorityGroupPasses(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FElementDrawer& ElementDrawer,
	FScreenPassRenderTarget& Output,
	FRDGTextureRef Depth,
	FInstanceCullingManager* InstanceCullingManager,
	ESceneDepthPriorityGroup DepthPriorityGroup)
{
	const bool bDrawMeshes = InstanceCullingManager && ElementDrawer.HasMeshes(DepthPriorityGroup);
	const bool bDrawTranslucentElements = ElementDrawer.HasTranslucentPrimitives(DepthPriorityGroup);
	FInstanceCullingManager* InstanceCullingManagerForMeshes = bDrawMeshes ? InstanceCullingManager : nullptr;

	// Substrate data might not be produced in certain cases (e.g., path tracer). Clear it to please the validation of the base pass uniform buffers.
	if (bDrawMeshes
		&& Substrate::IsSubstrateEnabled()
		&& Substrate::UsesSubstrateMaterialBuffer(View.GetShaderPlatform())
		&& View.SubstrateViewData.SceneData->TopLayerTexture
		&& !HasBeenProduced(View.SubstrateViewData.SceneData->TopLayerTexture))
	{
		FRDGTextureClearInfo ClearInfo;
		AddClearRenderTargetPass(GraphBuilder, View.SubstrateViewData.SceneData->TopLayerTexture, ClearInfo);
	}

	const FIntRect ViewRect = Output.ViewRect;

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("ElementDrawer(%s)", DepthPriorityGroup == SDPG_World ? TEXT("SDPG_World") : TEXT("SDPG_Foreground")),
		CreateElementDrawerPassParameters(GraphBuilder, View, InstanceCullingManagerForMeshes, false, Output, Depth),
		ERDGPassFlags::Raster,
		[&View, &ElementDrawer, DepthPriorityGroup, bDrawMeshes, ViewRect](FRDGAsyncTask, FRHICommandList& RHICmdList)
	{
		const FMeshPassProcessorRenderState DrawRenderState = CreateElementDrawerRenderState(RHICmdList, ViewRect, true);
		const uint32 NumInstances = 1;
		const bool bWriteAlphaCoverage = true;

		if (bDrawMeshes)
		{
			DrawElementDrawerMeshes(RHICmdList, View, DrawRenderState, ElementDrawer, DepthPriorityGroup, false);
		}

		ElementDrawer.DrawBatchedElements(RHICmdList, DrawRenderState, View, EBlendModeFilter::OpaqueAndMasked, DepthPriorityGroup, NumInstances, bWriteAlphaCoverage);
	});

	Output.LoadAction = ERenderTargetLoadAction::ELoad;

	if (!bDrawMeshes && !bDrawTranslucentElements)
	{
		return;
	}

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("ElementDrawerTranslucent(%s)", DepthPriorityGroup == SDPG_World ? TEXT("SDPG_World") : TEXT("SDPG_Foreground")),
		CreateElementDrawerPassParameters(GraphBuilder, View, InstanceCullingManagerForMeshes, true, Output, Depth),
		ERDGPassFlags::Raster,
		[&View, &ElementDrawer, DepthPriorityGroup, bDrawMeshes, bDrawTranslucentElements, ViewRect](FRDGAsyncTask, FRHICommandList& RHICmdList)
	{
		// Depth tested against the opaque primitives, but doesn't write depth.
		const FMeshPassProcessorRenderState DrawRenderState = CreateElementDrawerRenderState(RHICmdList, ViewRect, false);

		if (bDrawMeshes)
		{
			DrawElementDrawerMeshes(RHICmdList, View, DrawRenderState, ElementDrawer, DepthPriorityGroup, true);
		}

		if (bDrawTranslucentElements)
		{
			// Writing alpha coverage makes FBatchedElements blend translucent elements with SE_BLEND_AlphaBlend, which accumulates coverage.
			const uint32 NumInstances = 1;
			const bool bWriteAlphaCoverage = true;
			ElementDrawer.DrawBatchedElements(RHICmdList, DrawRenderState, View, EBlendModeFilter::Translucent, DepthPriorityGroup, NumInstances, bWriteAlphaCoverage);
		}
	});
}

} // namespace

void AddElementDrawerPasses(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FElementDrawer& ElementDrawer,
	const FScreenPassRenderTarget& Output,
	FRDGTextureRef WorldDepth,
	FInstanceCullingManager* InstanceCullingManager)
{
	check(Output.IsValid());
	check(!WorldDepth || (WorldDepth->Desc.Extent == Output.Texture->Desc.Extent && WorldDepth->Desc.NumSamples == Output.Texture->Desc.NumSamples));

	const bool bHasWorldPrimitives = ElementDrawer.HasPrimitives(SDPG_World) || ElementDrawer.HasMeshes(SDPG_World);
	const bool bHasForegroundPrimitives = ElementDrawer.HasPrimitives(SDPG_Foreground) || ElementDrawer.HasMeshes(SDPG_Foreground);

	if (!bHasWorldPrimitives && !bHasForegroundPrimitives)
	{
		// The caller still expects a cleared output.
		if (Output.LoadAction == ERenderTargetLoadAction::EClear)
		{
			AddClearRenderTargetPass(GraphBuilder, Output.Texture);
		}
		return;
	}

	const FRDGTextureDesc DepthDesc = FRDGTextureDesc::Create2D(
		Output.Texture->Desc.Extent,
		PF_DepthStencil,
		FClearValueBinding::DepthFar,
		TexCreate_DepthStencilTargetable,
		1,
		Output.Texture->Desc.NumSamples);

	auto CreateClearedDepth = [&GraphBuilder, &DepthDesc]()
	{
		FRDGTextureRef Depth = GraphBuilder.CreateTexture(DepthDesc, TEXT("ElementDrawer.Depth"));
		AddClearDepthStencilPass(GraphBuilder, Depth);
		return Depth;
	};

	FScreenPassRenderTarget Target = Output;

	if (bHasWorldPrimitives)
	{
		AddElementDrawerDepthPriorityGroupPasses(GraphBuilder, View, ElementDrawer, Target, WorldDepth ? WorldDepth : CreateClearedDepth(), InstanceCullingManager, SDPG_World);
	}

	if (bHasForegroundPrimitives)
	{
		AddElementDrawerDepthPriorityGroupPasses(GraphBuilder, View, ElementDrawer, Target, CreateClearedDepth(), InstanceCullingManager, SDPG_Foreground);
	}
}

FScreenPassTexture RenderElementDrawerToOverlay(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FElementDrawer& ElementDrawer, const TCHAR* Name)
{
	FRDGTextureRef WorldDepth = nullptr;
	if (ElementDrawer.HasPrimitives(SDPG_World) || ElementDrawer.HasMeshes(SDPG_World))
	{
		const FSceneTextures* SceneTextures = View.GetSceneTexturesChecked();
		FRDGTextureRef SceneDepth = SceneTextures ? SceneTextures->Depth.Resolve : nullptr;

		if (SceneDepth && HasBeenProduced(SceneDepth) && IsDepthOrStencilFormat(SceneDepth->Desc.Format) && SceneDepth->Desc.NumSamples == 1
			&& !EnumHasAnyFlags(SceneDepth->Desc.Flags, TexCreate_Memoryless))
		{
			// A copy, since the primitives write their depth.
			const FRDGTextureDesc WorldDepthDesc = FRDGTextureDesc::Create2D(View.ViewRect.Size(), SceneDepth->Desc.Format, SceneDepth->Desc.ClearValue, TexCreate_DepthStencilTargetable);
			WorldDepth = GraphBuilder.CreateTexture(WorldDepthDesc, TEXT("ElementDrawer.SceneDepth"));

			const uint32 SourceSlice = SceneDepth->Desc.ArraySize > 1 && IStereoRendering::IsASecondaryView(View) ? 1 : 0;
			DepthCopy::AddDepthCopyPSPass(
				GraphBuilder,
				View.ShaderMap,
				SceneDepth,
				WorldDepth,
				FIntRect(FIntPoint::ZeroValue, View.ViewRect.Size()),
				View.ViewRect.Min,
				SourceSlice);
		}
	}

	const FIntRect ViewRect(FIntPoint::ZeroValue, View.ViewRect.Size());
	const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(ViewRect.Size(), PF_B8G8R8A8, FClearValueBinding::Transparent, TexCreate_ShaderResource | TexCreate_RenderTargetable);
	FRDGTextureRef Texture = GraphBuilder.CreateTexture(Desc, Name);

	AddElementDrawerPasses(GraphBuilder, View, ElementDrawer, FScreenPassRenderTarget(Texture, ViewRect, ERenderTargetLoadAction::EClear), WorldDepth);
	return FScreenPassTexture(Texture, ViewRect);
}
