// Copyright Epic Games, Inc. All Rights Reserved.

#include "Passes/CompositePassDeltaKeyer.h"

#include "Engine/Texture.h"
#include "Passes/CompositeCorePassProxy.h"
#include "PixelShaderUtils.h"
#include "TextureResource.h"

#if WITH_EDITOR
#include "Application/ThrottleManager.h"
#endif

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
		SHADER_PARAMETER(FUintVector2, InputTextureSize)
		SHADER_PARAMETER(FVector3f, KeyColor)
		SHADER_PARAMETER(FVector4f, Params0)
		SHADER_PARAMETER(FVector4f, Params1)
		SHADER_PARAMETER(uint32, bVisualizeAlpha)
		SHADER_PARAMETER(uint32, bInvertAlpha)
		SHADER_PARAMETER(uint32, DespillMethod)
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

			FPassTexture Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPassInputArray& Inputs, const FPassContext& PassContext) const override
			{
				RDG_EVENT_SCOPE_STAT(GraphBuilder, FCompositeDeltaKeyer, "Composite.DeltaKeyer");
				RDG_GPU_STAT_SCOPE(GraphBuilder, FCompositeDeltaKeyer);

				check(ValidateInputs(Inputs));

				const UE::CompositeCore::FResourceMetadata& Metadata = Inputs[0].Metadata;
				const FScreenPassTexture& Input = Inputs[0].Texture;
				FScreenPassRenderTarget Output = Inputs.OverrideOutput;

				// If the override output is provided, it means that this is the last pass in post processing.
				if (!Output.IsValid())
				{
					Output = CreateOutputRenderTarget(GraphBuilder, InView, PassContext.OutputViewRect, Input.Texture->Desc, TEXT("DeltaKeyerCompositePass"));
				}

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
				PassParameters->KeyColor = FVector3f(KeyColor);
				PassParameters->Params0 = Params0;
				PassParameters->Params1 = Params1;
				PassParameters->DespillMethod = DespillMethod;
				PassParameters->bVisualizeAlpha = static_cast<uint32>(bVisualizeAlpha);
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

				return UE::CompositeCore::FPassTexture{ MoveTemp(Output), Metadata };
			}

			FLinearColor KeyColor = FLinearColor::White;
			FVector4f Params0 = FVector4f::Zero();
			FVector4f Params1 = FVector4f::Zero();
			uint32 DespillMethod = 0;
			FLinearColor DespillColor = FLinearColor::White;
			bool bVisualizeAlpha = false;
			bool bInvertAlpha = false;
			TWeakObjectPtr<UTexture> CleanPlateWeakPtr;
		};
	}
}

UCompositePassDeltaKeyer::UCompositePassDeltaKeyer(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, KeyColor(FLinearColor::Green)
	, ColorTolerance(0.08f, 1.0f)
	, AlphaThreshold(0.0f, 1.0f)
	, ChromaticityOnly(1.0f)
	, DespillMethod(ECompositeDeltaKeyerDespillMethod::Default)
	, DespillStrength(1.0f)
	, FringeGamma(2.2f)
	, bVisualizeAlpha(false)
	, bInvertAlpha(false)
{
}

UCompositePassDeltaKeyer::~UCompositePassDeltaKeyer() = default;

bool UCompositePassDeltaKeyer::GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FSceneRenderingBulkObjectAllocator& InFrameAllocator, FCompositeCorePassProxy*& OutProxy) const
{
	using namespace UE::CompositeCore;

	FCompositePassDeltaKeyerProxy* Proxy = InFrameAllocator.Create<FCompositePassDeltaKeyerProxy>(UE::CompositeCore::FPassInputDeclArray{ InputDecl });
	Proxy->KeyColor = KeyColor;
	Proxy->Params0 = FVector4f(ColorTolerance.X, ColorTolerance.Y, AlphaThreshold.X, AlphaThreshold.Y);
	Proxy->Params1 = FVector4f(DespillStrength, FringeGamma, FMath::Clamp(ChromaticityOnly, 0.0f, 1.0f), 0.0f);
	Proxy->DespillMethod = static_cast<uint32>(DespillMethod);
	Proxy->bInvertAlpha = bInvertAlpha;
	Proxy->bVisualizeAlpha = bVisualizeAlpha;
	Proxy->CleanPlateWeakPtr = CleanPlate;

	OutProxy = Proxy;
	return true;
}

#if WITH_EDITOR
void UCompositePassDeltaKeyer::PreEditChange(FProperty* PropertyThatWillChange)
{
	Super::PreEditChange(PropertyThatWillChange);

	if (!PropertyThatWillChange)
	{
		return;
	}

	const FName PropertyName = PropertyThatWillChange->GetFName();
	const bool bIsBooleanProperty = CastField<const FBoolProperty>(PropertyThatWillChange) != nullptr;

	if (PropertyName != GET_MEMBER_NAME_CHECKED(ThisClass, bIsEnabled)
		&& PropertyName != GET_MEMBER_NAME_CHECKED(ThisClass, KeyColor)
		&& PropertyName != GET_MEMBER_NAME_CHECKED(ThisClass, CleanPlate)
		&& !bIsBooleanProperty
		)
	{
		/**
		* For properties not included in the list above, we want to keep the editor ticking so that
		* result from sliding their (SNumericEntryBox) values can be observed in real-time.
		* 
		* Unlike component transform customizations which prevent throttling explicitly
		* (see .PreventThrottling(true)) we don't appear to have a metadata property for this.
		* 
		* As an alternative solution we directly disable throttling from the slate manager,
		* and re-enable it once the value is set.
		*/
		FSlateThrottleManager::Get().DisableThrottle(true);
		bEditorThrottleDisabled = true;
	}
}

void UCompositePassDeltaKeyer::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (bEditorThrottleDisabled && PropertyChangedEvent.ChangeType != EPropertyChangeType::Interactive)
	{
		FSlateThrottleManager::Get().DisableThrottle(false);
		bEditorThrottleDisabled = false;
	}
}
#endif

