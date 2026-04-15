// Copyright Epic Games, Inc. All Rights Reserved.

#include "Render/GUILayer/DisplayClusterGuiLayerController.h"

#include "IDisplayClusterShaders.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"

#include "Async/Async.h"
#include "Framework/Application/SlateApplication.h"
#include "Engine/Console.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Misc/DisplayClusterGlobals.h"
#include "Misc/DisplayClusterLog.h"
#include "Render/Viewport/IDisplayClusterViewportProxy.h"
#include "ShaderParameters/DisplayClusterShaderParameters_Overlay.h"
#include "Slate/SceneViewport.h"


TAutoConsoleVariable<int32> CVarPropagateGui(
	TEXT("nDisplay.GUI.Propagate"),
	1,
	TEXT("Show GUI on viewports\n")
	TEXT("0 : Hidden     - never rendered to the backbuffer\n")
	TEXT("1 : Whole      - GUI is rendered in backbuffer space\n")
	TEXT("2 : Propagated - GUI is rendered to nDisplay viewports\n")
	TEXT("Other values are treated as '0'.\n"),
	ECVF_RenderThreadSafe
);


FDisplayClusterGuiLayerController::FDisplayClusterGuiLayerController()
	: bEnabled(GDisplayCluster ? GDisplayCluster->GetOperationMode() == EDisplayClusterOperationMode::Cluster : false)
{
	if (bEnabled)
	{
		// GameThread only intialization
		AsyncTask(ENamedThreads::GameThread, [this]()
			{
				FSlateApplication::Get().OnPreTick().AddRaw(this, &FDisplayClusterGuiLayerController::HandleSlatePreTick);
			});
	}
}

FDisplayClusterGuiLayerController& FDisplayClusterGuiLayerController::Get()
{
	static FDisplayClusterGuiLayerController Instance;
	return Instance;
}

FIntPoint FDisplayClusterGuiLayerController::GetGuiLayerTextureSize()
{
	if (bEnabled && GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
	{
		return GEngine->GameViewport->Viewport->GetSizeXY();
	}

	return FIntPoint::ZeroValue;
}

FRDGTextureRef FDisplayClusterGuiLayerController::ProcessFinalTexture_RenderThread(FRDGBuilder& GraphBuilder, FRDGTextureRef FinalTexture)
{
	checkSlow(IsInRenderingThread());
	checkSlow(FinalTexture);

	// Nothing to do if not active
	if (!bEnabled)
	{
		return FinalTexture;
	}

	// Make sure our buffer duplicate is valid
	if (!TexViewportOriginalRHI.IsValid())
	{
		return FinalTexture;
	}

	// Create an RDG texture reference to the original game viewport's texture that we stored before Slate rendering
	FRDGTextureRef Output = RegisterExternalTexture(GraphBuilder, TexViewportOriginalRHI.GetReference(), TEXT("nD.TexViewportOriginalRHI"));
	if (!Output)
	{
		return FinalTexture;
	}

	// Conditionally draw the GUI on top of the scene view
	if (OutputMode == EGuiOutputMode::Whole)
	{
		if (!TexViewportGUILayerRHI.IsValid())
		{
			return FinalTexture;
		}

		const FIntPoint SceneTextureSize = Output->Desc.Extent;

		// Prepare textures for drawing
		FRDGTextureRef GUITexture  = RegisterExternalTexture(GraphBuilder, TexViewportGUILayerRHI, TEXT("nD.TexViewportGUILayerRHI"));
		FRDGTextureRef TempTexture = CreateTextureFrom_RenderThread(GraphBuilder, Output, TEXT("nD.TexTempSceneRDG"), Output->Desc.Extent);

		// Make a copy to the input texture
		AddCopyTexturePass(GraphBuilder, Output, TempTexture, FRHICopyTextureInfo{});

		// Draw the GUI layer on top of the nD viewport
		IDisplayClusterShaders::Get().AddDrawOverlayPass(GraphBuilder,
			FDisplayClusterShaderParameters_Overlay
			{
				.BaseTexture    = TempTexture, // Scene color (temp copy)
				.OverlayTexture = GUITexture,  // GUI layer
				.OutputTexture  = Output,      // Scene color (original viewport)
			});
	}

	// If everything Ok, return the original viewport's buffer
	return Output;
}

void FDisplayClusterGuiLayerController::ProcessPostRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, const FSceneViewFamily& ViewFamiliy, const IDisplayClusterViewportProxy* ViewportProxy)
{
	checkSlow(IsInRenderingThread());
	checkSlow(ViewportProxy);

	if (!bEnabled)
	{
		return;
	}

	// Nothing to do if GUI layer propagation is not active
	if (OutputModeRT != EGuiOutputMode::Propagated)
	{
		return;
	}

	// Validate both input and internal data
	if (!ViewportProxy || !TexViewportOriginalRHI.IsValid() || !TexViewportGUILayerRHI.IsValid())
	{
		return;
	}

	TArray<FRHITexture*> Textures;
	TArray<FIntRect>     Regions;

	// Get nD viewport's buffer
	if (ViewportProxy->GetResourcesWithRects_RenderThread(EDisplayClusterViewportResourceType::InternalRenderTargetEntireRectResource, Textures, Regions))
	{
		if (Textures.Num() > 0 && Regions.Num() > 0 && Textures[0])
		{
			const FIntPoint DCViewportSize = Regions[0].Size();

			// Prepare textures for drawing
			FRDGTextureRef TexViewportGUILayerRDG = RegisterExternalTexture(GraphBuilder, TexViewportGUILayerRHI, TEXT("nD.TexViewportGUILayerRHI"));
			FRDGTextureRef TexDCViewportRDG       = RegisterExternalTexture(GraphBuilder, Textures[0], *Textures[0]->GetName().ToString());
			FRDGTextureRef TexTempDCViewportRDG   = CreateTextureFrom_RenderThread(GraphBuilder, Textures[0], TEXT("nD.TexTempDCViewportRDG"), DCViewportSize);

			// Make a copy to the input texture
			FRHICopyTextureInfo CopyInfo;
			CopyInfo.Size = FIntVector{ DCViewportSize.X, DCViewportSize.Y, 1 };
			CopyInfo.SourcePosition = FIntVector{ Regions[0].Min.X, Regions[0].Min.Y, 0 };
			AddCopyTexturePass(GraphBuilder, TexDCViewportRDG, TexTempDCViewportRDG, CopyInfo);

			FDisplayClusterShaderParameters_Overlay Parameters;
			Parameters.OverlayTexture = TexViewportGUILayerRDG; // GUI layer
			Parameters.BaseTexture    = TexTempDCViewportRDG;   // Scene color (copy of nD viewport)
			Parameters.OutputTexture  = TexDCViewportRDG;       // Scene color (original nD viewport)

			// Draw the GUI layer on top of the nD viewport
			IDisplayClusterShaders::Get().AddDrawOverlayPass(GraphBuilder, Parameters);
		}
	}
}

FDisplayClusterGuiLayerController::EGuiOutputMode FDisplayClusterGuiLayerController::GetOutputMode() const
{
	const int32 Value = CVarPropagateGui.GetValueOnAnyThread();

	switch (Value)
	{
	case 0:  return EGuiOutputMode::Hidden;
	case 1:  return EGuiOutputMode::Whole;
	case 2:  return EGuiOutputMode::Propagated;
	default: return EGuiOutputMode::Hidden;
	}
}

void FDisplayClusterGuiLayerController::HandleSlatePreTick(float InDeltaTime)
{
	checkSlow(IsInGameThread());

	// Nothing to do if disabled
	if (!bEnabled)
	{
		return;
	}

	// Read the cvar once per frame
	OutputMode = GetOutputMode();

	ENQUEUE_RENDER_COMMAND(FlushCanvasRT)(
		[this, NewOutputMode = OutputMode](FRHICommandListImmediate& RHICmdList)
		{
			// Update the corresponding flag
			OutputModeRT = NewOutputMode;

			// Get game viewport's current render target
			FTextureRHIRef ViewportRTT = GetViewportRTT_RenderThread();
			if (!ViewportRTT.IsValid())
			{
				return;
			}

			// Create a buffer duplicate, but float16
			UpdateTempTexture_RenderThread(RHICmdList, TexViewportGUILayerRHI, ViewportRTT, TEXT("nD.TexViewportGUILayerRHI"), PF_FloatRGBA);
			if (!TexViewportGUILayerRHI.IsValid())
			{
				return;
			}

			// Store the original viewport's buffer, and substitute is with our float16 buffer
			TexViewportOriginalRHI = ViewportRTT;
			SetViewportRTT_RenderThread(TexViewportGUILayerRHI);

			// Clear out texture to transparent to let Slate renderer produce a clear GUI layer
			FRDGBuilder GraphBuilder(RHICmdList);
			FRDGTextureRef TexViewportGUILayerRDG = RegisterExternalTexture(GraphBuilder, TexViewportGUILayerRHI.GetReference(), TEXT("nD.TexViewportGUILayerRDG"));
			AddClearRenderTargetPass(GraphBuilder, TexViewportGUILayerRDG, FLinearColor::Transparent);

			GraphBuilder.Execute();
		});
}

FTextureRHIRef FDisplayClusterGuiLayerController::GetViewportRTT_RenderThread()
{
	checkSlow(IsInRenderingThread());

	if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
	{
		return GEngine->GameViewport->Viewport->GetRenderTargetTexture();
	}

	return nullptr;
}

void FDisplayClusterGuiLayerController::SetViewportRTT_RenderThread(FTextureRHIRef& NewRTT)
{
	checkSlow(IsInRenderingThread());
	checkSlow(NewRTT.IsValid());

	if (NewRTT.IsValid())
	{
		if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
		{
			static_cast<FSceneViewport*>(GEngine->GameViewport->Viewport)->SetRenderTargetTextureRenderThread(NewRTT);
		}
	}
}

void FDisplayClusterGuiLayerController::UpdateTempTexture_RenderThread(
	FRHICommandListImmediate& RHICmdList,
	FTextureRHIRef& StorageTexture,
	FTextureRHIRef& FromTexture,
	const TCHAR* Name,
	EPixelFormat PixelFormat
)
{
	if (!FromTexture.IsValid())
	{
		return;
	}

	// Create new one if not exists
	if (!StorageTexture.IsValid())
	{
		StorageTexture = CreateTextureFrom_RenderThread(RHICmdList, FromTexture, Name, PixelFormat);
	}

	// Re-create if different size
	if (FromTexture->GetDesc().Extent != StorageTexture->GetDesc().Extent)
	{
		StorageTexture = CreateTextureFrom_RenderThread(RHICmdList, FromTexture, Name, PixelFormat);
	}
}

FTextureRHIRef FDisplayClusterGuiLayerController::CreateTextureFrom_RenderThread(FRHICommandListImmediate& RHICmdList, FTextureRHIRef& FromTexture, const TCHAR* Name, EPixelFormat PixelFormat)
{
	if (!FromTexture.IsValid())
	{
		return nullptr;
	}

	// Use original format and size
	const EPixelFormat Format = (PixelFormat != PF_Unknown ? PixelFormat : FromTexture->GetDesc().Format);
	const FIntPoint Size = FromTexture->GetDesc().Extent;

	// Prepare description
	FRHITextureCreateDesc Desc =
		FRHITextureCreateDesc::Create2D(Name, Size.X, Size.Y, Format)
		.SetClearValue(FClearValueBinding::Transparent)
		.SetNumMips(1)
		.SetFlags(ETextureCreateFlags::ShaderResource | ETextureCreateFlags::RenderTargetable)
		.SetInitialState(ERHIAccess::SRVMask);

	// Create texture
	return RHICmdList.CreateTexture(Desc);
}

FRDGTextureRef FDisplayClusterGuiLayerController::CreateTextureFrom_RenderThread(
	FRDGBuilder& GraphBuilder,
	const TCHAR* Name,
	const FIntPoint& Size,
	EPixelFormat PixelFormat,
	ETextureCreateFlags CreateFlags = TexCreate_ShaderResource | TexCreate_RenderTargetable,
	const FClearValueBinding& ClearValueBinding = FClearValueBinding::Transparent)
{
	const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(Size, PixelFormat, ClearValueBinding, CreateFlags);
	return GraphBuilder.CreateTexture(Desc, Name);
}

FRDGTextureRef FDisplayClusterGuiLayerController::CreateTextureFrom_RenderThread(FRDGBuilder& GraphBuilder, FRDGTextureRef& FromTexture, const TCHAR* Name, const FIntPoint& Size)
{
	if (!FromTexture)
	{
		return nullptr;
	}

	const FIntPoint NewSize = (Size == FIntPoint::ZeroValue ? FromTexture->Desc.Extent : Size);
	return CreateTextureFrom_RenderThread(GraphBuilder, Name, NewSize, FromTexture->Desc.Format);
}

FRDGTextureRef FDisplayClusterGuiLayerController::CreateTextureFrom_RenderThread(FRDGBuilder& GraphBuilder, FRHITexture* FromTexture, const TCHAR* Name, const FIntPoint& Size)
{
	if (!FromTexture)
	{
		return nullptr;
	}

	const FIntPoint NewSize = (Size == FIntPoint::ZeroValue ? FromTexture->GetDesc().Extent : Size);
	return CreateTextureFrom_RenderThread(GraphBuilder, Name, NewSize, FromTexture->GetFormat());
}
