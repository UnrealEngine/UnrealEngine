// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "Math/Color.h"
#include "Math/Float16Color.h"
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "RHIGPUReadback.h"
#include "SceneTexturesConfig.h"
#include "SceneView.h"
#include "UnrealClient.h"
#include "Templates/Function.h"

namespace UE::Composite::Tests
{

// Shared viewport size used by all unit tests (wide enough to keep center pixels
// clear of blur boundaries; small enough for fast texture allocation and readback).
inline const FIntPoint GTestViewSize(64, 32);

// Expected values assume the default display gamma, so test views do not follow the configurable engine setting.
inline constexpr float GTestDisplayGamma = 2.2f;

// Owns all game-thread resources needed to create a minimal FSceneView for
// render-thread dispatch: a dummy render target, a view family, and the view itself.
// Members are declared in construction order so that DummyRT is alive when ViewFamily
// is constructed (ViewFamily stores a pointer to the render target).
struct FCompositeTestView
{
private:
	struct FDummyRenderTarget final : public FRenderTarget
	{
		float DisplayGammaOverride = 0.0f;

		virtual FIntPoint GetSizeXY() const override { return GTestViewSize; }

		virtual float GetDisplayGamma() const override
		{
			return DisplayGammaOverride > 0.0f ? DisplayGammaOverride : FRenderTarget::GetDisplayGamma();
		}
	};

	FDummyRenderTarget     DummyRT;
	FSceneViewFamily       ViewFamily;
	TUniquePtr<FSceneView> TestView;

public:
	/** Display gamma for the view; zero uses the engine's configurable display gamma instead. */
	explicit FCompositeTestView(float DisplayGammaOverride = GTestDisplayGamma)
		: ViewFamily(FSceneViewFamily::ConstructionValues(&DummyRT, nullptr, FEngineShowFlags(ESFIM_Game))
			.SetTime(FGameTime()))
	{
		DummyRT.DisplayGammaOverride = DisplayGammaOverride;

		FSceneViewInitOptions ViewInitOptions;
		ViewInitOptions.ViewFamily         = &ViewFamily;
		ViewInitOptions.ViewOrigin         = FVector::ZeroVector;
		ViewInitOptions.ViewRotationMatrix = FMatrix::Identity;
		ViewInitOptions.ProjectionMatrix   = FMatrix::Identity;
		ViewInitOptions.SetViewRectangle(FIntRect(FIntPoint::ZeroValue, GTestViewSize));
		TestView = MakeUnique<FSceneView>(ViewInitOptions);
	}

	FSceneView* Get() const { return TestView.Get(); }
};

BEGIN_SHADER_PARAMETER_STRUCT(FCompositeTestUploadParameters, )
	RDG_TEXTURE_ACCESS(InputTexture, ERHIAccess::CopyDest)
END_SHADER_PARAMETER_STRUCT()

// Fills every texel of a PF_A32B32G32R32F or PF_FloatRGBA texture with Fill(Row, Col).
// Fill runs immediately; the data is uploaded by a copy pass when the graph executes.
inline void UploadPixels(FRDGBuilder& GraphBuilder, FRDGTextureRef Texture, TFunctionRef<FLinearColor(int32 Row, int32 Col)> Fill, const TCHAR* PassName)
{
	const FIntPoint Extent = Texture->Desc.Extent;
	const bool bHalfFloat = Texture->Desc.Format == PF_FloatRGBA;
	check(bHalfFloat || Texture->Desc.Format == PF_A32B32G32R32F);

	const int32 BytesPerPixel = static_cast<int32>(bHalfFloat ? sizeof(FFloat16Color) : sizeof(FLinearColor));
	TArray<uint8> PixelData;
	PixelData.SetNumUninitialized(Extent.X * Extent.Y * BytesPerPixel);
	for (int32 Row = 0; Row < Extent.Y; ++Row)
	{
		for (int32 Col = 0; Col < Extent.X; ++Col)
		{
			const FLinearColor Color = Fill(Row, Col);
			const int32 Index = Row * Extent.X + Col;
			if (bHalfFloat)
			{
				reinterpret_cast<FFloat16Color*>(PixelData.GetData())[Index] = FFloat16Color(Color);
			}
			else
			{
				reinterpret_cast<FLinearColor*>(PixelData.GetData())[Index] = Color;
			}
		}
	}

	FCompositeTestUploadParameters* Params = GraphBuilder.AllocParameters<FCompositeTestUploadParameters>();
	Params->InputTexture = Texture;

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("CompositeTest.Upload(%s)", PassName), Params,
		ERDGPassFlags::Copy | ERDGPassFlags::NeverCull,
		[Params, Extent, BytesPerPixel, PixelData = MoveTemp(PixelData)](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			RHICmdList.UpdateTexture2D(
				Params->InputTexture->GetRHI(),
				0,
				FUpdateTextureRegion2D(0, 0, 0, 0, Extent.X, Extent.Y),
				Extent.X * BytesPerPixel,
				PixelData.GetData());
		});
}

// Returns one texel of a PF_A32B32G32R32F or PF_FloatRGBA readback.
// The copy into Readback must have completed on the GPU.
inline FLinearColor ReadbackTexel(FRHIGPUTextureReadback& Readback, FIntPoint Texel, EPixelFormat Format = PF_A32B32G32R32F)
{
	check(Format == PF_FloatRGBA || Format == PF_A32B32G32R32F);

	int32 RowPitchInPixels = 0;
	const void* Data = Readback.Lock(RowPitchInPixels);
	checkf(Data != nullptr, TEXT("GPU readback Lock() returned null - the copy was not enqueued or a GPU error occurred"));

	const int32 Index = Texel.Y * RowPitchInPixels + Texel.X;
	FLinearColor Result;
	if (Format == PF_FloatRGBA)
	{
		Result = static_cast<const FFloat16Color*>(Data)[Index].GetFloats();
	}
	else
	{
		Result = static_cast<const FLinearColor*>(Data)[Index];
	}

	Readback.Unlock();
	return Result;
}

// Enqueues a batch of RDG passes on the render thread and blocks the game thread until
// they complete. Work receives an open FRDGBuilder and the view; the graph is executed and
// the GPU drained internally so callers only need to add passes.
// PostWork (optional) runs once the GPU is idle — use it to lock
// GPU readbacks (FRHIGPUTextureReadback::Lock) that were enqueued during Work.
// An unset scene color format (no renderer has run) is set to PF_FloatRGBA for the dispatch.
inline void DispatchAndWait(
	FSceneView* ViewPtr,
	TUniqueFunction<void(FRDGBuilder&, const FSceneView&)> Work,
	TUniqueFunction<void(FRHICommandListImmediate&)> PostWork = {})
{
	FEvent* Signal = FGenericPlatformProcess::GetSynchEventFromPool(true);

	ENQUEUE_RENDER_COMMAND(CompositeTestDispatch)(
		[ViewPtr, Signal, Work = MoveTemp(Work), PostWork = MoveTemp(PostWork)](FRHICommandListImmediate& RHICmdList) mutable
		{
			const FSceneTexturesConfig SavedConfig = FSceneTexturesConfig::Get();
			const bool bOverrideColorFormat = SavedConfig.ColorFormat == PF_Unknown;
			if (bOverrideColorFormat)
			{
				FSceneTexturesConfig Config = SavedConfig;
				Config.ColorFormat = PF_FloatRGBA;
				FSceneTexturesConfig::Set(Config);
			}

			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("CompositeTestDispatch"), ERDGBuilderFlags::ParallelExecute);
			Work(GraphBuilder, *ViewPtr);
			GraphBuilder.Execute();

			if (bOverrideColorFormat)
			{
				FSceneTexturesConfig::Set(SavedConfig);
			}

			RHICmdList.SubmitAndBlockUntilGPUIdle();
			if (PostWork) { PostWork(RHICmdList); }
			Signal->Trigger();
		});

	Signal->Wait();
	FGenericPlatformProcess::ReturnSynchEventToPool(Signal);
}

} // namespace UE::Composite::Tests
