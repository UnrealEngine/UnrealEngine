// Copyright Epic Games, Inc. All Rights Reserved.

#include "Passes/CompositePassDilation.h"

#include "Passes/CompositeCorePassProxy.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneView.h"
#include "ScreenPass.h"

DECLARE_GPU_STAT_NAMED(FCompositeDilation, TEXT("Composite.Dilation"));

class FCompositePassDilationShader : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FCompositePassDilationShader);
	SHADER_USE_PARAMETER_STRUCT(FCompositePassDilationShader, FGlobalShader);

	// DILATION_SIZE drives the LDS tile halo and the neighbor kernel:
	//   1 → 8-neighbor (3×3 minus center), 1 pixel per dispatch
	//   2 → 24-neighbor (5×5 minus center), 2 pixels per dispatch
	// The C++ dispatch loop uses DILATION_SIZE=2 greedily, then DILATION_SIZE=1 for any
	// remaining pixel — same reach as N×DILATION_SIZE=1 but up to half the dispatch count.
	class FDilationSize : SHADER_PERMUTATION_RANGE_INT("DILATION_SIZE", 1, 2);
	class FErode : SHADER_PERMUTATION_BOOL("MORPHOLOGY_ERODE");
	using FPermutationDomain = TShaderPermutationDomain<FDilationSize, FErode>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT(FScreenPassTextureInput, Input)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Output)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWOutputTexture)
		SHADER_PARAMETER(uint32, bInvertedAlpha)
		SHADER_PARAMETER(uint32, bOpacifyOutput)
		SHADER_PARAMETER(float, AlphaThreshold)
	END_SHADER_PARAMETER_STRUCT()

	static inline void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		OutEnvironment.SetDefine(TEXT("TILE_SIZE"), ThreadGroupSize);

		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}

	static const uint32 ThreadGroupSize = 16;
};

IMPLEMENT_GLOBAL_SHADER(FCompositePassDilationShader, "/Plugin/CompositeCore/Private/CompositeCoreDilate.usf", "MainCS", SF_Compute);

namespace UE::Composite::Private
{

FPassTexture FCompositePassDilationProxy::Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPassInputArray& Inputs, const FPassContext& PassContext) const
{
	RDG_EVENT_SCOPE_STAT(GraphBuilder, FCompositeDilation, "Composite.Dilation");

	check(ValidateInputs(Inputs));
	check(Size >= 1);

	const UE::CompositeCore::FResourceMetadata& Metadata = Inputs[0].Metadata;
	const FScreenPassTexture& InputTexture = Inputs[0].Texture;

	FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(InView.GetFeatureLevel());

	FScreenPassRenderTarget Output = Inputs.OverrideOutput;
	if (Output.IsValid())
	{
		if (!ensureMsgf(!!(Output.Texture->Desc.Flags & TexCreate_UAV), TEXT("CompositePassDilation: OverrideOutput texture '%s' was not created with TexCreate_UAV; ignoring override and allocating an internal output instead."), Output.Texture->Name))
		{
			Output = {};
		}
		else if (!ensureMsgf(Output.ViewRect.Size() == InputTexture.ViewRect.Size(), TEXT("CompositePassDilation: OverrideOutput viewport (%dx%d) does not match input viewport (%dx%d); ignoring override and allocating an internal output instead."), Output.ViewRect.Size().X, Output.ViewRect.Size().Y, InputTexture.ViewRect.Size().X, InputTexture.ViewRect.Size().Y))
		{
			Output = {};
		}
	}
	if (!Output.IsValid())
	{
		Output = CreateOutputRenderTarget(GraphBuilder, InView, InputTexture.ViewRect, InputTexture.Texture->Desc, TEXT("CompositeDilationOutput"));
	}

	// Input and Output viewports must be the same size: the dilation kernel operates at a fixed
	// resolution throughout the ping-pong chain, and the final iteration writes directly to Output.
	const FIntPoint TextureSize = InputTexture.ViewRect.Size();
	checkf(Output.ViewRect.Size() == TextureSize,
		TEXT("CompositePassDilation: Input viewport (%dx%d) and Output viewport (%dx%d) must be the same size."),
		TextureSize.X, TextureSize.Y, Output.ViewRect.Size().X, Output.ViewRect.Size().Y);

	const FRDGTextureDesc PingPongDesc = FRDGTextureDesc::Create2D(TextureSize, Output.Texture->Desc.Format, FClearValueBinding::Black, TexCreate_UAV | TexCreate_ShaderResource | TexCreate_RenderTargetable);
	FRDGTextureRef PingPong[2] = {
		GraphBuilder.CreateTexture(PingPongDesc, TEXT("CompositeDilationPingPong0")),
		GraphBuilder.CreateTexture(PingPongDesc, TEXT("CompositeDilationPingPong1"))
	};

	// Greedy dispatch: consume DILATION_SIZE=2 steps (2 pixels each) until fewer than 2 pixels
	// remain, then finish with DILATION_SIZE=1. Same total pixel reach as Size×DILATION_SIZE=1
	// but up to half the number of GPU dispatches.
	// Pixel tracks pixels consumed so far (stepping by 2); Iteration counts actual dispatches.
	int32 Iteration = 0;
	for (int32 Pixel = 0; Pixel < Size; Pixel += 2, ++Iteration)
	{
		const int32 StepSize = FMath::Min(Size - Pixel, 2);

		// Determine read source: first iteration reads from input, subsequent alternate ping-pong.
		FScreenPassTexture ReadTexture;
		if (Iteration == 0)
		{
			ReadTexture = InputTexture;
		}
		else
		{
			const int32 ReadIndex = (Iteration - 1) % 2;
			ReadTexture = FScreenPassTexture(PingPong[ReadIndex], FIntRect(FIntPoint::ZeroValue, TextureSize));
		}

		// Final iteration writes directly to Output; intermediate writes to ping-pong.
		const bool bFinalIteration = (Pixel + StepSize >= Size);
		FRDGTextureRef WriteTexture;
		FScreenPassTextureViewportParameters OutputViewportParams;
		if (bFinalIteration)
		{
			WriteTexture = Output.Texture;
			OutputViewportParams = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Output));
		}
		else
		{
			const int32 WriteIndex = Iteration % 2;
			WriteTexture = PingPong[WriteIndex];
			OutputViewportParams = GetScreenPassTextureViewportParameters(
				FScreenPassTextureViewport(FScreenPassTexture(WriteTexture, FIntRect(FIntPoint::ZeroValue, TextureSize))));
		}

		FCompositePassDilationShader::FPermutationDomain PermutationVector;
		PermutationVector.Set<FCompositePassDilationShader::FDilationSize>(StepSize);
		PermutationVector.Set<FCompositePassDilationShader::FErode>(bErode);
		TShaderMapRef<FCompositePassDilationShader> ComputeShader(GlobalShaderMap, PermutationVector);

		FCompositePassDilationShader::FParameters* PassParameters = GraphBuilder.AllocParameters<FCompositePassDilationShader::FParameters>();
		PassParameters->Input = GetScreenPassTextureInput(ReadTexture, TStaticSamplerState<SF_Point>::GetRHI());
		PassParameters->Output = OutputViewportParams;
		PassParameters->RWOutputTexture = GraphBuilder.CreateUAV(WriteTexture);
		PassParameters->bInvertedAlpha = static_cast<uint32>(Metadata.bInvertedAlpha);
		PassParameters->bOpacifyOutput = 0;
		PassParameters->AlphaThreshold = AlphaThreshold;

		// Dispatch over the write viewport so the final iteration always covers the full output.
		const FIntPoint DispatchSize = bFinalIteration ? Output.ViewRect.Size() : TextureSize;
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("Composite.Dilation %s (%dx%d) [pix:%d/%d step:%d]", bErode ? TEXT("Erode") : TEXT("Dilate"), TextureSize.X, TextureSize.Y, Pixel, Size, StepSize),
			ERDGPassFlags::Compute,
			ComputeShader,
			PassParameters,
			FComputeShaderUtils::GetGroupCount(DispatchSize, FCompositePassDilationShader::ThreadGroupSize)
		);
	}

	return UE::CompositeCore::FPassTexture{ MoveTemp(Output), Metadata };
}

}  // namespace UE::Composite::Private

UCompositePassDilation::UCompositePassDilation(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, Mode(ECompositeDilationMode::Dilate)
	, Size(1)
{
}

UCompositePassDilation::~UCompositePassDilation() = default;

bool UCompositePassDilation::GetIsActive() const
{
	return Super::GetIsActive() && Size >= 1;
}

FCompositeCorePassProxy* UCompositePassDilation::GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator) const
{
	using namespace UE::Composite::Private;

	FCompositePassDilationProxy* Proxy = InFrameAllocator.Create<FCompositePassDilationProxy>(UE::CompositeCore::FPassInputDeclArray{ InputDecl });
	Proxy->Size = Size;
	Proxy->bErode = (Mode == ECompositeDilationMode::Erode);
	Proxy->AlphaThreshold = AlphaThreshold;

	return Proxy;
}
