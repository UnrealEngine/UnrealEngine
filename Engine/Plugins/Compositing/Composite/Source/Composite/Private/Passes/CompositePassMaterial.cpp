// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Passes/CompositePassMaterial.h"

#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "RHIShaderPlatform.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "SystemTextures.h"
#include "PostProcess/PostProcessMaterialInputs.h"

DECLARE_GPU_STAT_NAMED(FCompositeMaterial, TEXT("Composite.Material"));

namespace UE
{
	namespace Composite
	{
		namespace Private
		{
			/**
			* Returns true when material output cannot be shared between post-processing locations. Conservative when
			* scene-texture usage cannot be established.
			*/
			static bool NeedsLocationSpecificInputs(const UMaterialInterface* InMaterial)
			{
				checkSlow(IsInGameThread() || IsInParallelGameThread());

				const UMaterial* BaseMaterial = InMaterial ? InMaterial->GetMaterial() : nullptr;
				// This location implicitly uses the view's separate-translucency texture as its output basis.
				if (BaseMaterial == nullptr || InMaterial->GetBlendableLocation(BaseMaterial) == BL_TranslucencyAfterDOF)
				{
					return true;
				}

				// MIR does not yet record all location dependencies, including eye adaptation, in the shader map.
				if (InMaterial->IsUsingNewHLSLGenerator())
				{
					return true;
				}

				const FMaterialResource* MaterialResource = InMaterial->GetMaterialResource(GMaxRHIShaderPlatform);
				const FMaterialShaderMap* ShaderMap = MaterialResource ? MaterialResource->GetGameThreadShaderMap() : nullptr;

				// Eye adaptation is updated between SSR input and tonemap, independently of scene-texture usage.
				return ShaderMap == nullptr || ShaderMap->NeedsSceneTextures() || ShaderMap->UsesEyeAdaptation();
			}
		}
	}
}

class FCompositePassMaterialProxy : public FCompositeCorePassProxy
{
public:
	IMPLEMENT_COMPOSITE_PASS(FCompositePassMaterialProxy);

	using FCompositeCorePassProxy::FCompositeCorePassProxy;

	/* Post-process material weak pointer. */
	TWeakObjectPtr<UMaterialInterface> Material;

	/** Whether this proxy runs as a standalone pass (outside the normal post-process pipeline). */
	bool bStandalone = false;
	bool bDepthProcessing = false;
	EPixelFormat DepthOutputFormat = PF_FloatRGBA;

	UE::CompositeCore::FPassTexture Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const UE::CompositeCore::FPassInputArray& Inputs, const UE::CompositeCore::FPassContext& PassContext) const override
	{
		RDG_EVENT_SCOPE_STAT(GraphBuilder, FCompositeMaterial, "Composite.Material");

		check(ValidateInputs(Inputs));

		const UE::CompositeCore::FResourceMetadata& Metadata = Inputs[0].Metadata;

		FSceneTextureShaderParameters SceneTextures = PassContext.SceneTextures;
		if (bStandalone)
		{
			// Create dummy scene textures for preprocessing — the full scene hasn't rendered yet.
			// We build these manually using GSystemTextures rather than calling
			// CreateSceneTextureShaderParameters, which depends on FRDGSystemTextures that may
			// not be initialized yet (and creating them would conflict with the renderer later).
			FSceneTextureUniformParameters* DummyParams = GraphBuilder.AllocParameters<FSceneTextureUniformParameters>();
			const FRDGTextureRef BlackDummy = GSystemTextures.GetBlackDummy(GraphBuilder);
			const FRDGTextureRef DepthDummy = GSystemTextures.GetDepthDummy(GraphBuilder);
			DummyParams->PointClampSampler = TStaticSamplerState<SF_Point>::GetRHI();
			DummyParams->SceneColorTextureSampler = DummyParams->PointClampSampler;
			DummyParams->SceneDepthTextureSampler = DummyParams->PointClampSampler;
			DummyParams->ScenePartialDepthTextureSampler = DummyParams->PointClampSampler;
			DummyParams->CustomDepthTextureSampler = DummyParams->PointClampSampler;
			DummyParams->GBufferVelocityTextureSampler = DummyParams->PointClampSampler;
			DummyParams->GBufferATextureSampler = DummyParams->PointClampSampler;
			DummyParams->GBufferBTextureSampler = DummyParams->PointClampSampler;
			DummyParams->GBufferCTextureSampler = DummyParams->PointClampSampler;
			DummyParams->GBufferDTextureSampler = DummyParams->PointClampSampler;
			DummyParams->SceneDepthAuxTextureSampler = DummyParams->PointClampSampler;
			DummyParams->SceneColorTexture = BlackDummy;
			DummyParams->SceneDepthTexture = DepthDummy;
			DummyParams->ScenePartialDepthTexture = DepthDummy;
			DummyParams->GBufferATexture = BlackDummy;
			DummyParams->GBufferBTexture = BlackDummy;
			DummyParams->GBufferCTexture = BlackDummy;
			DummyParams->GBufferDTexture = BlackDummy;
			DummyParams->GBufferETexture = BlackDummy;
			DummyParams->GBufferFTexture = BlackDummy;
			DummyParams->GBufferVelocityTexture = BlackDummy;
			DummyParams->GBufferSGGXTexture = BlackDummy;
			DummyParams->ScreenSpaceAOTexture = BlackDummy;
			DummyParams->CustomDepthTexture = DepthDummy;
			DummyParams->CustomStencilTexture = GraphBuilder.CreateSRV(FRDGTextureSRVDesc(GSystemTextures.GetStencilDummy(GraphBuilder)));
			DummyParams->SceneDepthAuxTexture = BlackDummy;
			DummyParams->SceneDepthTextureArray = GSystemTextures.GetDefaultTexture(GraphBuilder, ETextureDimension::Texture2DArray, PF_B8G8R8A8, FClearValueBinding::Black);
			DummyParams->SceneDepthAuxTextureArray = DummyParams->SceneDepthTextureArray;
			DummyParams->CustomDepthTextureArray = GSystemTextures.GetDefaultTexture(GraphBuilder, ETextureDimension::Texture2DArray, PF_DepthStencil, FClearValueBinding::Black);
			DummyParams->CustomStencilTextureArray = DummyParams->CustomStencilTexture;
			SceneTextures.SceneTextures = GraphBuilder.CreateUniformBuffer(DummyParams);

			// Ensure the view has a valid uniform buffer. During early preprocessing (e.g. scene captures),
			// the ViewUniformBuffer may not be initialized yet. Create a minimal one with essential fields
			// so that post-process material UV computation works correctly.
			if (!InView.ViewUniformBuffer.IsValid())
			{
				const FIntPoint Extent = Inputs[0].Texture.Texture ? Inputs[0].Texture.Texture->Desc.Extent : FIntPoint(1, 1);
				const float Width = static_cast<float>(Extent.X);
				const float Height = static_cast<float>(Extent.Y);

				FViewUniformShaderParameters MinimalViewParameters;
				MinimalViewParameters.ViewSizeAndInvSize = FVector4f(Width, Height, 1.0f / Width, 1.0f / Height);
				MinimalViewParameters.BufferSizeAndInvSize = FVector4f(Width, Height, 1.0f / Width, 1.0f / Height);
				MinimalViewParameters.PreExposure = 1.0f;
				MinimalViewParameters.OneOverPreExposure = 1.0f;

				const_cast<FSceneView&>(InView).ViewUniformBuffer =
					TUniformBufferRef<FViewUniformShaderParameters>::CreateUniformBufferImmediate(MinimalViewParameters, UniformBuffer_SingleFrame);
			}
		}

		FPostProcessMaterialInputs PostInputs = Inputs.ToPostProcessInputs(GraphBuilder, SceneTextures);
		PostInputs.OverrideOutput = Inputs.OverrideOutput;
		PostInputs.bStandalonePass = bStandalone;
		// Inputs may be external textures or cached outputs still needed by other layers and locations.
		PostInputs.bAllowSceneColorInputAsOutput = false;

		if (bDepthProcessing)
		{
			// Intermediate depth passes use the same explicit float precision as the final depth target.
			// The material API accepts an output target OR a format override, never both.
			PostInputs.OutputFormat = PostInputs.OverrideOutput.IsValid() ? PF_Unknown : DepthOutputFormat;
			// The source can be a shared media texture. Never let the material renderer reuse it as output.
			PostInputs.bAllowSceneColorInputAsOutput = false;
		}
		else if (!bStandalone && !PostInputs.OverrideOutput.IsValid())
		{
			// Preserve layer coverage even if the scene color format has no alpha channel.
			// An override output already determines the format and cannot be combined with OutputFormat.
			PostInputs.OutputFormat = GetIntermediateFormat(GetSceneColorFormatChecked());
		}

		constexpr bool bEvenIfPendingKill = false;
		constexpr bool bThreadsafeTest = true;
		if (Material.IsValid(bEvenIfPendingKill, bThreadsafeTest))
		{
			FScreenPassTexture Output = AddPostProcessMaterialPass(GraphBuilder, InView, PostInputs, Material.GetEvenIfUnreachable());

			return UE::CompositeCore::FPassTexture{ MoveTemp(Output), Metadata };
		}

		return UE::CompositeCore::FPassTexture{ PostInputs.ReturnUntouchedSceneColorForPostProcessing(GraphBuilder), Metadata };
	}
};


UCompositePassMaterial::UCompositePassMaterial(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{

}

UCompositePassMaterial::~UCompositePassMaterial() = default;

bool UCompositePassMaterial::GetIsActive() const
{
	return Super::GetIsActive() && IsValid(PostProcessMaterial) && PostProcessMaterial->IsPostProcessMaterial();
}

bool UCompositePassMaterial::CanProcessDepth() const
{
	const UMaterial* BaseMaterial = PostProcessMaterial ? PostProcessMaterial->GetMaterial() : nullptr;
	if (!BaseMaterial || !PostProcessMaterial->IsPostProcessMaterial())
	{
		return false;
	}
	const EBlendableLocation Location = PostProcessMaterial->GetBlendableLocation(BaseMaterial);
	// Instance overrides change scheduling, but shader pre-exposure is compiled from the base material.
	return Location != BL_TranslucencyAfterDOF
		&& (BaseMaterial->bDisablePreExposureScale || BaseMaterial->BlendableLocation == BL_SceneColorAfterTonemapping);
}

FCompositeCorePassProxy* UCompositePassMaterial::GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator) const
{
	FCompositePassMaterialProxy* Proxy = InFrameAllocator.Create<FCompositePassMaterialProxy>(UE::CompositeCore::FPassInputDeclArray{ InputDecl });
	Proxy->Material = InContext.bIsDepthProcessing && !CanProcessDepth() ? nullptr : PostProcessMaterial;
	Proxy->bStandalone = InContext.bIsPreprocessing;
	Proxy->bDepthProcessing = InContext.bIsDepthProcessing;
	Proxy->DepthOutputFormat = InContext.DepthOutputFormat;

	// Preprocessing runs once. Otherwise, share only when the shader map reports no location-specific inputs.
	if (!InContext.bIsPreprocessing && UE::Composite::Private::NeedsLocationSpecificInputs(PostProcessMaterial))
	{
		InContext.bNeedsSceneTextures = true;
	}

	return Proxy;
}
