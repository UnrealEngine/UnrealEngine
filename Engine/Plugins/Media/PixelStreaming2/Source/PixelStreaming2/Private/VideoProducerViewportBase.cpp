// Copyright Epic Games, Inc. All Rights Reserved.

#include "VideoProducerViewportBase.h"

#include "GlobalShader.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/Geometry.h"
#include "Layout/WidgetPath.h"
#include "PixelCaptureInputFrameRHI.h"

namespace UE::PixelStreaming2
{
	bool FVideoProducerViewportBase::IsFrameAlreadyCopied()
	{
#if PLATFORM_MAC
		return true;
#else
		return false;
#endif
	}
	
	bool FVideoProducerViewportBase::ShouldCaptureViewport()
	{
		return false;
	}

	void FVideoProducerViewportBase::CalculateCaptureRegion(TSharedRef<SViewport> Viewport, TSharedRef<SWindow> Window)
	{
		check(IsInGameThread());

		FScopeLock CSLock(&CaptureRectCS);
	
		CaptureRect = FIntRect(0, 0, 0, 0);
	
		FGeometry InnerWindowGeometry = Window->GetWindowGeometryInWindow();
	
		// Find the widget path relative to the window
		FArrangedChildren JustWindow(EVisibility::Visible);
		JustWindow.AddWidget(FArrangedWidget(Window, InnerWindowGeometry));
	
		FWidgetPath WidgetPath(Window, JustWindow);
		if (WidgetPath.ExtendPathTo(FWidgetMatcher(Viewport), EVisibility::Visible))
		{
			FArrangedWidget ArrangedWidget = WidgetPath.FindArrangedWidget(Viewport).Get(FArrangedWidget::GetNullWidget());
		
			FVector2D Position = ArrangedWidget.Geometry.GetAbsolutePosition();
			FVector2D Size = ArrangedWidget.Geometry.GetAbsoluteSize();
		
			CaptureRect = FIntRect(
				Position.X,
				Position.Y,
				Position.X + Size.X,
				Position.Y + Size.Y);
		}
	}

	void FVideoProducerViewportBase::OnBackBufferReadyToPresent(SWindow& Window, const FTextureRHIRef& BackBuffer)
	{	
		if(!ShouldCaptureViewport())
		{
			return;
		}
		
		if (!TargetWindow.IsValid() || !TargetWindow.HasSameObject(&Window))
		{
			return;
		}
	
		FScopeLock CSLock(&CaptureRectCS);
	
		if (CaptureRect.IsEmpty())
		{
			return;
		}
	
		// Ensure the capture rect in the CopyInfo is in the bound of InputTexture.
		FIntPoint VirtualPos{
			FMath::Min(FMath::Max(CaptureRect.Min.X, 0), BackBuffer->GetDesc().Extent.X),
			FMath::Min(FMath::Max(CaptureRect.Min.Y, 0), BackBuffer->GetDesc().Extent.Y)
		};
		FIntPoint VirtualSize{
			FMath::Min(CaptureRect.Width(), FMath::Max((BackBuffer->GetDesc().Extent.X - VirtualPos.X), 0)),
			FMath::Min(CaptureRect.Height(), FMath::Max((BackBuffer->GetDesc().Extent.Y - VirtualPos.Y), 0))
		};
	
		if (VirtualSize == FIntPoint::ZeroValue)
		{
			return; // discard for copying nothing
		}
	
		TRefCountPtr<IPooledRenderTarget> OutTexture;
		{
			FRDGBuilder GraphBuilder(FRHICommandListImmediate::Get());
			FRDGTextureRef InputTexture = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(BackBuffer, *Window.GetTitle().ToString()));
			FRDGTextureRef CroppedTexture = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(VirtualSize, InputTexture->Desc.Format, FClearValueBinding::None, GetTexCreateFlags()), TEXT("VideoProducerPIEViewport"));
	
			FRHICopyTextureInfo CopyInfo;
			CopyInfo.SourcePosition = FIntVector(VirtualPos.X, VirtualPos.Y, 0);
			CopyInfo.Size = FIntVector(VirtualSize.X, VirtualSize.Y, 1);

			AddCopyTexturePass(GraphBuilder, InputTexture, CroppedTexture, CopyInfo);

#if PLATFORM_MAC
			// On Mac specifically, we need to add one more pass to render to a cpu readable texture for AVCodecs
			FRDGTextureRef StagingTexture = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(CroppedTexture->Desc.Extent, EPixelFormat::PF_B8G8R8A8, FClearValueBinding::None, ETextureCreateFlags::CPUReadback), TEXT("VideoProducerPIEViewport MAC Staging"));
			
			AddDrawTexturePass(GraphBuilder, GetGlobalShaderMap(GMaxRHIFeatureLevel), CroppedTexture, StagingTexture, FRDGDrawTextureInfo());

			GraphBuilder.QueueTextureExtraction(StagingTexture, &OutTexture);
#else
			GraphBuilder.QueueTextureExtraction(CroppedTexture, &OutTexture);
#endif
		
			GraphBuilder.Execute();
		}
		
		PushFrame(FPixelCaptureInputFrameRHI(OutTexture->GetRHI()));
	}
} // namespace UE::PixelStreaming2