// Copyright Epic Games, Inc. All Rights Reserved.

#include "Passes/CompositePassDeltaKeyer.h"

#include "Engine/Texture.h"
#include "Passes/CompositeCorePassProxy.h"
#include "PixelShaderUtils.h"
#include "TextureResource.h"

DECLARE_GPU_STAT_NAMED(FCompositeDeltaKeyer, TEXT("Composite.DeltaKeyer"));

class FCompositePassDeltaKeyerShader : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FCompositePassDeltaKeyerShader);
	SHADER_USE_PARAMETER_STRUCT(FCompositePassDeltaKeyerShader, FGlobalShader);

	class FUseCleanPlate : SHADER_PERMUTATION_BOOL("USE_CLEAN_PLATE");
	using FPermutationDomain = TShaderPermutationDomain<FUseCleanPlate>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, InputSampler)
		SHADER_PARAMETER_TEXTURE(Texture2D, CleanPlateTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, CleanPlateSampler)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWOutputTexture)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Output)
		SHADER_PARAMETER(uint32, InputEncoding)
		SHADER_PARAMETER(uint32, CleanPlateEncoding)
		SHADER_PARAMETER(FUintVector2, InputTextureSize)
		SHADER_PARAMETER(FVector3f, KeyColor)
		SHADER_PARAMETER(FVector4f, Params0)
		SHADER_PARAMETER(FVector4f, Params1)
		SHADER_PARAMETER(uint32, DespillMethod)
		SHADER_PARAMETER(uint32, bInvertAlpha)
	END_SHADER_PARAMETER_STRUCT()

	static inline void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		OutEnvironment.SetDefine(TEXT("TILE_SIZE"), ThreadGroupSize);

		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}

	static const uint32 ThreadGroupSize = 16;
};
IMPLEMENT_GLOBAL_SHADER(FCompositePassDeltaKeyerShader, "/Plugin/Composite/Private/CompositeDeltaKeyer.usf", "MainCS", SF_Compute);


namespace UE
{
	namespace CompositeCore
	{
		class FCompositePassDeltaKeyerProxy : public FCompositeCorePassProxy
		{
		public:
			using FCompositeCorePassProxy::FCompositeCorePassProxy;

			FPassOutput Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPassInputArray& Inputs, const FPassContext& PassContext) const override
			{
				RDG_EVENT_SCOPE_STAT(GraphBuilder, FCompositeDeltaKeyer, "Composite.DeltaKeyer");
				RDG_GPU_STAT_SCOPE(GraphBuilder, FCompositeDeltaKeyer);

				const UE::CompositeCore::FResourceMetadata& Metadata = Inputs[0].Metadata;
				const FScreenPassTexture& Input = Inputs[0].Texture;
				FScreenPassRenderTarget Output = Inputs.OverrideOutput;

				// If the override output is provided, it means that this is the last pass in post processing.
				if (!Output.IsValid())
				{
					Output = CreateOutputRenderTarget(GraphBuilder, InView, PassContext.OutputViewRect, Input.Texture->Desc, TEXT("DeltaKeyerCompositePass"));
				}

				//CleanPlateWeakPtr.get()

				FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(InView.GetFeatureLevel());
				const FIntPoint TextureSize = Input.Texture->Desc.Extent;

				const bool bSameSize = Output.ViewRect.Size() == Input.ViewRect.Size();
				const FScreenPassTextureViewportParameters InputParameters = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Input));
				const FScreenPassTextureViewportParameters OutputParameters = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Output));

				FCompositePassDeltaKeyerShader::FParameters* PassParameters = GraphBuilder.AllocParameters<FCompositePassDeltaKeyerShader::FParameters>();
				PassParameters->InputTexture = Input.Texture;
				PassParameters->InputSampler = bSameSize ? TStaticSamplerState<SF_Point>::GetRHI() : TStaticSamplerState<SF_Bilinear>::GetRHI();
				PassParameters->RWOutputTexture = GraphBuilder.CreateUAV(Output.Texture);
				PassParameters->Input = InputParameters;
				PassParameters->Output = OutputParameters;
				PassParameters->InputEncoding = static_cast<uint32>(Inputs[0].Metadata.Encoding);
				PassParameters->CleanPlateEncoding = CleanPlateEncoding;
				PassParameters->KeyColor = FVector3f(KeyColor);
				PassParameters->Params0 = Params0;
				PassParameters->Params1 = Params1;
				PassParameters->DespillMethod = DespillMethod;
				PassParameters->bInvertAlpha = static_cast<uint32>(bInvertAlpha);
	
				bool bUseCleanPlate = false;
				PassParameters->CleanPlateTexture = GBlackTexture->TextureRHI;
				PassParameters->CleanPlateSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();

				if (CleanPlateWeakPtr.IsValid(false, true))
				{
					if (const FTextureResource* TextureResource = CleanPlateWeakPtr->GetResource())
					{
						PassParameters->CleanPlateTexture = TextureResource->TextureRHI;
						bUseCleanPlate = true;
					}
				}

				FCompositePassDeltaKeyerShader::FPermutationDomain PermutationVector;
				PermutationVector.Set<FCompositePassDeltaKeyerShader::FUseCleanPlate>(bUseCleanPlate);

				TShaderMapRef<FCompositePassDeltaKeyerShader> ComputeShader(GlobalShaderMap, PermutationVector);
				FComputeShaderUtils::AddPass(
					GraphBuilder,
					RDG_EVENT_NAME("Composite.DeltaKeyer (%dx%d)", TextureSize.X, TextureSize.Y),
					ERDGPassFlags::Compute,
					ComputeShader,
					PassParameters,
					FComputeShaderUtils::GetGroupCount(TextureSize, FCompositePassDeltaKeyerShader::ThreadGroupSize)
				);

				return UE::CompositeCore::FPassOutput{ MoveTemp(Output), Metadata, PassOutputOverride };
			}

			FLinearColor KeyColor = FLinearColor::White;
			FVector4f Params0 = FVector4f::Zero();
			FVector4f Params1 = FVector4f::Zero();
			uint32 DespillMethod = 0;
			bool bInvertAlpha = false;
			TWeakObjectPtr<UTexture> CleanPlateWeakPtr;
			uint32 CleanPlateEncoding = 0;
		};
	}
}

UCompositePassDeltaKeyer::UCompositePassDeltaKeyer(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, KeyColor(FLinearColor::Green)
	, ColorTolerance(1.0f)
	, EdgeSoftness(1.0f)
	, AlphaClipRange(0.0f, 1.0f)
	, DespillMethod(ECompositeDeltaKeyerDespillMethod::None)
	, DespillStrength(1.0f)
	, bInvertAlpha(false)
{
}

UCompositePassDeltaKeyer::~UCompositePassDeltaKeyer() = default;

bool UCompositePassDeltaKeyer::GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FSceneRenderingBulkObjectAllocator& InFrameAllocator, FCompositeCorePassProxy*& OutProxy) const
{
	using namespace UE::CompositeCore;

	FCompositePassDeltaKeyerProxy* Proxy = InFrameAllocator.Create<FCompositePassDeltaKeyerProxy>(UE::CompositeCore::FPassInputDeclArray{ InputDecl });
	Proxy->KeyColor = KeyColor;
	Proxy->Params0 = FVector4f(ColorTolerance, EdgeSoftness, AlphaClipRange.X, AlphaClipRange.Y);
	Proxy->Params1 = FVector4f(DespillStrength, 0.0f, 0.0f, 0.0f);
	Proxy->DespillMethod = static_cast<uint32>(DespillMethod);
	Proxy->bInvertAlpha = bInvertAlpha;
	Proxy->CleanPlateWeakPtr = CleanPlate;
	Proxy->CleanPlateEncoding = IsValid(CleanPlate) ? static_cast<uint32>(CleanPlate->GetGammaSpace()) : 0;

	OutProxy = Proxy;
	return true;
}

