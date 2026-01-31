// Copyright Epic Games, Inc. All Rights Reserved.

#include "AccumulationDOFTemporalUpscaler.h"
#include "AccumulationDOFLog.h"
#include "AccumulationDOFShaders.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneView.h"
#include "Engine/TextureRenderTarget2D.h"
#include "TextureResource.h"

using namespace AccumulationDOF;

FAccumulationDOFTemporalUpscaler::FAccumulationDOFTemporalUpscaler(UTextureRenderTarget2D* InAccumulatedRT, float InProgressBarFraction)
	: AccumulatedRT(InAccumulatedRT)
	, ProgressBarFraction(InProgressBarFraction)
{
	check(InAccumulatedRT);
}

UE::Renderer::Private::ITemporalUpscaler::FOutputs FAccumulationDOFTemporalUpscaler::AddPasses(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FInputs& Inputs) const
{
	UTextureRenderTarget2D* AccumulatedRTObj = AccumulatedRT.Get();
	if (!ensure(AccumulatedRTObj))
	{
		FOutputs Outputs;
		Outputs.FullRes = Inputs.SceneColor;
		Outputs.NewHistory = MakeRefCount<FHistory>();
		return Outputs;
	}

	FTextureRenderTargetResource* AccumulatedResource = AccumulatedRTObj->GameThread_GetRenderTargetResource();
	if (!AccumulatedResource)
	{
		FOutputs Outputs;
		Outputs.FullRes = Inputs.SceneColor;
		Outputs.NewHistory = MakeRefCount<FHistory>();
		return Outputs;
	}

	const FIntRect OutputViewRect = Inputs.OutputViewRect;

	// Guard against invalid view rect (minimized viewport, disabled pass, etc.)
	if (OutputViewRect.Width() <= 0 || OutputViewRect.Height() <= 0)
	{
		FOutputs Outputs;
		Outputs.FullRes = Inputs.SceneColor;
		Outputs.NewHistory = MakeRefCount<FHistory>();
		return Outputs;
	}

	if (!Inputs.SceneColor.IsValid() || Inputs.SceneColor.Texture == nullptr)
	{
		FOutputs Outputs;
		Outputs.FullRes = Inputs.SceneColor;
		Outputs.NewHistory = MakeRefCount<FHistory>();
		return Outputs;
	}

	FRHITexture* AccumulatedRHI = AccumulatedResource->GetRenderTargetTexture();
	if (!AccumulatedRHI)
	{
		FOutputs Outputs;
		Outputs.FullRes = Inputs.SceneColor;
		Outputs.NewHistory = MakeRefCount<FHistory>();
		return Outputs;
	}

	FRDGTextureRef AccumulatedRDG = GraphBuilder.RegisterExternalTexture(
		CreateRenderTarget(AccumulatedRHI, TEXT("AccumulationDOFAccumulated"))
	);

	const FIntPoint OutputExtent = Inputs.SceneColor.Texture->Desc.Extent;
	const EPixelFormat OutputFormat = Inputs.SceneColor.Texture->Desc.Format;

	FRDGTextureDesc OutputDesc = FRDGTextureDesc::Create2D(
		OutputExtent,
		OutputFormat,
		FClearValueBinding::Black,
		TexCreate_RenderTargetable | TexCreate_ShaderResource
	);

	FRDGTextureRef OutputTexture = GraphBuilder.CreateTexture(OutputDesc, TEXT("AccumulationDOFUpscalerOutput"));

	// Use our existing InjectToSceneColor shader to copy the accumulated result

	const bool bDrawProgressBar = ProgressBarFraction >= 0.0f;

	InjectToSceneColor(
		GraphBuilder,
		AccumulatedRDG,
		OutputTexture,
		OutputViewRect,
		ProgressBarFraction,
		bDrawProgressBar
	);

	FOutputs Outputs;

	Outputs.FullRes = FScreenPassTexture(OutputTexture, OutputViewRect);
	Outputs.NewHistory = MakeRefCount<FHistory>();

	return Outputs;
}

UE::Renderer::Private::ITemporalUpscaler* FAccumulationDOFTemporalUpscaler::Fork_GameThread(
	const FSceneViewFamily& ViewFamily) const
{
	return new FAccumulationDOFTemporalUpscaler(AccumulatedRT.Get(), ProgressBarFraction);
}
