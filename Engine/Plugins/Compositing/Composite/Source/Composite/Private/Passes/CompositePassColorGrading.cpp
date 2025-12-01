// Copyright Epic Games, Inc. All Rights Reserved.

#include "Passes/CompositePassColorGrading.h"

#include "SceneManagement.h"
#include "ScreenPass.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "Passes/CompositeCorePassProxy.h"

DECLARE_GPU_STAT_NAMED(FCompositeColorGrading, TEXT("Composite.ColorGrading"));

BEGIN_SHADER_PARAMETER_STRUCT(FColorGradingPerRangeParameters, )
	SHADER_PARAMETER(FVector4f, Saturation)
	SHADER_PARAMETER(FVector4f, Contrast)
	SHADER_PARAMETER(FVector4f, Gamma)
	SHADER_PARAMETER(FVector4f, Gain)
	SHADER_PARAMETER(FVector4f, Offset)
END_SHADER_PARAMETER_STRUCT()

class FCompositeColorGradingShader : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FCompositeColorGradingShader);
	SHADER_USE_PARAMETER_STRUCT(FCompositeColorGradingShader, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, InputSampler)
		SHADER_PARAMETER_STRUCT_REF(FWorkingColorSpaceShaderParameters, WorkingColorSpace)
		SHADER_PARAMETER_STRUCT(FColorGradingPerRangeParameters, Global)
		SHADER_PARAMETER_STRUCT(FColorGradingPerRangeParameters, Shadows)
		SHADER_PARAMETER_STRUCT(FColorGradingPerRangeParameters, Midtones)
		SHADER_PARAMETER_STRUCT(FColorGradingPerRangeParameters, Highlights)
		SHADER_PARAMETER(uint32, bUnpremult)
		SHADER_PARAMETER(float, ShadowsMax)
		SHADER_PARAMETER(float, HighlightsMin)
		SHADER_PARAMETER(float, HighlightsMax)
		SHADER_PARAMETER(uint32, bIsTemperatureWhiteBalance)
		SHADER_PARAMETER(float, WhiteTemp)
		SHADER_PARAMETER(float, WhiteTint)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static FColorGradingPerRangeParameters ToParameters(const FColorGradePerRangeSettings& InParams)
	{
		FColorGradingPerRangeParameters Output;
		Output.Saturation = FVector4f(InParams.Saturation);
		Output.Contrast = FVector4f(InParams.Contrast);
		Output.Gamma = FVector4f(InParams.Gamma);
		Output.Gain = FVector4f(InParams.Gain);
		Output.Offset = FVector4f(InParams.Offset);

		return Output;
	}
};
IMPLEMENT_GLOBAL_SHADER(FCompositeColorGradingShader, "/Plugin/Composite/Private/CompositeColorGrading.usf", "MainPS", SF_Pixel);

class FColorGradingCompositePassProxy : public FCompositeCorePassProxy
{
public:
	IMPLEMENT_COMPOSITE_PASS(FColorGradingCompositePassProxy);

	FColorGradingCompositePassProxy(UE::CompositeCore::FPassInputDeclArray InPassDeclaredInputs)
		: FCompositeCorePassProxy(MoveTemp(InPassDeclaredInputs))
	{ }

	UE::CompositeCore::FPassTexture Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const UE::CompositeCore::FPassInputArray& Inputs, const UE::CompositeCore::FPassContext& PassContext) const override
	{
		RDG_EVENT_SCOPE_STAT(GraphBuilder, FCompositeColorGrading, "Composite.ColorGrading");
		RDG_GPU_STAT_SCOPE(GraphBuilder, FCompositeColorGrading);

		check(ValidateInputs(Inputs));

		const UE::CompositeCore::FResourceMetadata& Metadata = Inputs[0].Metadata;
		const FScreenPassTexture& Input = Inputs[0].Texture;
		FScreenPassRenderTarget Output = Inputs.OverrideOutput;

		// If the override output is provided, it means that this is the last pass in post processing.
		if (!Output.IsValid())
		{
			Output = CreateOutputRenderTarget(GraphBuilder, InView, PassContext.OutputViewRect, Input.Texture->Desc, TEXT("ColorGradingCompositePass"));
		}

		FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(InView.GetFeatureLevel());
		FScreenPassTextureViewport Viewport = FScreenPassTextureViewport(Output);

		FCompositeColorGradingShader::FParameters* Parameters = GraphBuilder.AllocParameters<FCompositeColorGradingShader::FParameters>();
		Parameters->InputTexture = Input.Texture;
		Parameters->InputSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
		Parameters->WorkingColorSpace = GDefaultWorkingColorSpaceUniformBuffer.GetUniformBufferRef();
		Parameters->Global = FCompositeColorGradingShader::ToParameters(ColorGradingSettings.Global);
		Parameters->Shadows = FCompositeColorGradingShader::ToParameters(ColorGradingSettings.Shadows);
		Parameters->Midtones = FCompositeColorGradingShader::ToParameters(ColorGradingSettings.Midtones);
		Parameters->Highlights = FCompositeColorGradingShader::ToParameters(ColorGradingSettings.Highlights);
		Parameters->bUnpremult = bUnpremult;
		Parameters->ShadowsMax = ColorGradingSettings.ShadowsMax;
		Parameters->HighlightsMin = ColorGradingSettings.HighlightsMin;
		Parameters->HighlightsMax = ColorGradingSettings.HighlightsMax;
		Parameters->bIsTemperatureWhiteBalance = (TemperatureSettings.TemperatureType == ETemperatureMethod::TEMP_WhiteBalance);
		Parameters->WhiteTemp = TemperatureSettings.WhiteTemp;
		Parameters->WhiteTint = TemperatureSettings.WhiteTint;
		Parameters->RenderTargets[0] = Output.GetRenderTargetBinding();

		TShaderMapRef<FCompositeColorGradingShader> PixelShader(GlobalShaderMap);
		AddDrawScreenPass(
			GraphBuilder,
			RDG_EVENT_NAME("Composite.ColorGrading (%dx%d)", Viewport.Extent.X, Viewport.Extent.Y),
			InView,
			Viewport,
			Viewport,
			PixelShader,
			Parameters
		);

		return UE::CompositeCore::FPassTexture{ MoveTemp(Output), Metadata };
	}

	FCompositeTemperatureSettings TemperatureSettings;
	FColorGradingSettings ColorGradingSettings;
	bool bUnpremult = true;
};

UCompositePassColorGrading::UCompositePassColorGrading(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, bUnpremult{true}
	, TemperatureSettings{}
	, ColorGradingSettings{}
{
}

UCompositePassColorGrading::~UCompositePassColorGrading() = default;

bool UCompositePassColorGrading::GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator, FCompositeCorePassProxy*& OutProxy) const
{
	FColorGradingCompositePassProxy* Proxy = InFrameAllocator.Create<FColorGradingCompositePassProxy>(UE::CompositeCore::FPassInputDeclArray{ InputDecl });
	Proxy->TemperatureSettings = TemperatureSettings;
	Proxy->ColorGradingSettings = ColorGradingSettings;
	Proxy->bUnpremult = bUnpremult;

	OutProxy = Proxy;
	return true;
}

