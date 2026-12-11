// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Slate/WidgetRenderer.h"
#include "TextureResource.h"
#include "Input/HittestGrid.h"
#include "Layout/ArrangedChildren.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"
#include "Rendering/SlateDrawBuffer.h"
#include "TextureResource.h"
#include "Engine/TextureRenderTarget2D.h"

#if !UE_SERVER
#include "Interfaces/ISlateRHIRendererModule.h"
#endif // !UE_SERVER

#if WITH_EDITOR
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#include "RenderingAvailable.h"
#endif // WITH_EDITOR

#include "Widgets/LayerManager/STooltipPresenter.h"
#include "Widgets/Layout/SPopup.h"
#include "Framework/Application/SlateApplication.h"

#if WITH_EDITOR && !UE_SERVER
// A widget renderer constructed while the process could not render creates its 3D renderer once rendering is available.
// FApp::CanEverRender() turns true during a late bring-up before the RHI exists, so it is not enough on its own.
static ISlate3DRenderer* CreateSlate3DRendererIfNeeded(
	TSharedPtr<ISlate3DRenderer, ESPMode::ThreadSafe>& Renderer,
	TAtomic<ISlate3DRenderer*>& AtomicRenderer,
	bool bUseGammaSpace,
	bool bApplyColorDeficiencyCorrection)
{
	if (!Renderer && FCoreRenderDelegates::IsRenderingAvailable(ERenderingAvailablePhase::Resources))
	{
		TSharedPtr<ISlate3DRenderer, ESPMode::ThreadSafe> NewRenderer = FModuleManager::Get().LoadModuleChecked<ISlateRHIRendererModule>("SlateRHIRenderer").CreateSlate3DRenderer(bUseGammaSpace);
		if (NewRenderer)
		{
			NewRenderer->SetApplyColorDeficiencyCorrection(bApplyColorDeficiencyCorrection);
		}
		Renderer = MoveTemp(NewRenderer);
		AtomicRenderer.Store(Renderer.Get(), EMemoryOrder::SequentiallyConsistent);
	}
	return Renderer.Get();
}

namespace UE::WidgetRenderer::Private
{
	// Scene proxies can be created off the game thread, which cannot create the renderer, and a proxy created without it falls back for
	// good. Widget renderers constructed while the process could not render get it as soon as rendering is available instead.
	struct FWithoutRenderer
	{
		FCriticalSection Lock;
		TSet<FWidgetRenderer*> WidgetRenderers;
	};

	static FWithoutRenderer& GetWithoutRenderer()
	{
		static FWithoutRenderer WithoutRenderer;
		return WithoutRenderer;
	}
}

UE::RenderCore::FOnRenderingAvailableRegistration FWidgetRenderer::RenderingAvailableRegistration(ERenderingAvailablePhase::Resources, &FWidgetRenderer::HandleRenderingAvailable);

void FWidgetRenderer::HandleRenderingAvailable()
{
	UE::WidgetRenderer::Private::FWithoutRenderer& WithoutRenderer = UE::WidgetRenderer::Private::GetWithoutRenderer();

	// Ensure SlateRHIRenderer is loaded before acquiring WithoutRenderer.Lock so module startup cannot re-enter
	// and mutate WithoutRenderer.WidgetRenderers while we hold the lock.
	if (LIKELY(FApp::CanEverRender()))
	{
		FModuleManager::Get().LoadModuleChecked<ISlateRHIRendererModule>("SlateRHIRenderer");
	}

	// Drain one element at a time under the lock so a concurrent destructor or re-entrant add/remove cannot
	// invalidate an iterator or leave a dangling pointer.
	TArray<FWidgetRenderer*> PendingRenderers;
	{
		FScopeLock Lock(&WithoutRenderer.Lock);
		PendingRenderers = WithoutRenderer.WidgetRenderers.Array();
		WithoutRenderer.WidgetRenderers.Reset();
		for (FWidgetRenderer* WidgetRenderer : PendingRenderers)
		{
			CreateSlate3DRendererIfNeeded(WidgetRenderer->Renderer, WidgetRenderer->AtomicRenderer, WidgetRenderer->bUseGammaSpace, WidgetRenderer->bApplyColorDeficiencyCorrection);
		}
	}
}
#endif // WITH_EDITOR && !UE_SERVER

FWidgetRenderer::FWidgetRenderer(bool bUseGammaCorrection, bool bInClearTarget)
	: bPrepassNeeded(true)
	, bClearHitTestGrid(true)
	, bUseGammaSpace(bUseGammaCorrection)
	, bClearTarget(bInClearTarget)
	, ViewOffset(0.0f, 0.0f)
{
#if !UE_SERVER
#if WITH_EDITOR
	CreateSlate3DRendererIfNeeded(Renderer, AtomicRenderer, bUseGammaSpace, bApplyColorDeficiencyCorrection);
	if (!Renderer)
	{
		UE::WidgetRenderer::Private::FWithoutRenderer& WithoutRenderer = UE::WidgetRenderer::Private::GetWithoutRenderer();
		FScopeLock Lock(&WithoutRenderer.Lock);
		WithoutRenderer.WidgetRenderers.Add(this);
	}
#else
	if ( LIKELY(FApp::CanEverRender()) )
	{
		Renderer = FModuleManager::Get().LoadModuleChecked<ISlateRHIRendererModule>("SlateRHIRenderer").CreateSlate3DRenderer(bUseGammaSpace);
	}
#endif // WITH_EDITOR
#endif // !UE_SERVER
}

FWidgetRenderer::~FWidgetRenderer()
{
#if WITH_EDITOR && !UE_SERVER
	UE::WidgetRenderer::Private::FWithoutRenderer& WithoutRenderer = UE::WidgetRenderer::Private::GetWithoutRenderer();
	FScopeLock Lock(&WithoutRenderer.Lock);
	WithoutRenderer.WidgetRenderers.Remove(this);
#endif
}

ISlate3DRenderer* FWidgetRenderer::GetSlateRenderer()
{
#if WITH_EDITOR && !UE_SERVER
	// A scene proxy created before the first draw needs the renderer. Scene proxies can also be created off the game thread, which must
	// not create it.
	if (IsInGameThread())
	{
		return CreateSlate3DRendererIfNeeded(Renderer, AtomicRenderer, bUseGammaSpace, bApplyColorDeficiencyCorrection);
	}
	return AtomicRenderer.Load(EMemoryOrder::SequentiallyConsistent);
#else
	return Renderer.Get();
#endif
}

bool FWidgetRenderer::EnsureSlateRenderer()
{
#if WITH_EDITOR && !UE_SERVER
	return CreateSlate3DRendererIfNeeded(Renderer, AtomicRenderer, bUseGammaSpace, bApplyColorDeficiencyCorrection) != nullptr;
#else
	return FApp::CanEverRender();
#endif
}

void FWidgetRenderer::SetUseGammaCorrection(bool bInUseGammaSpace)
{
	bUseGammaSpace = bInUseGammaSpace;

#if !UE_SERVER
	if (Renderer)
	{
		Renderer->SetUseGammaCorrection(bInUseGammaSpace);
	}
#endif
}

void FWidgetRenderer::SetApplyColorDeficiencyCorrection(bool bInApplyColorCorrection)
{
#if WITH_EDITOR && !UE_SERVER
	bApplyColorDeficiencyCorrection = bInApplyColorCorrection;
#endif

#if !UE_SERVER
	if (Renderer)
	{
		Renderer->SetApplyColorDeficiencyCorrection(bInApplyColorCorrection);
	}
#endif
}

UTextureRenderTarget2D* FWidgetRenderer::DrawWidget(const TSharedRef<SWidget>& Widget, FVector2D DrawSize)
{
	if ( LIKELY(FApp::CanEverRender()) )
	{
		UTextureRenderTarget2D* RenderTarget = FWidgetRenderer::CreateTargetFor(DrawSize, TF_Bilinear, bUseGammaSpace);

		DrawWidget(RenderTarget, Widget, DrawSize, 0, false);

		return RenderTarget;
	}

	return nullptr;
}

UTextureRenderTarget2D* FWidgetRenderer::CreateTargetFor(FVector2D DrawSize, TextureFilter InFilter, bool bUseGammaCorrection)
{
	if ( LIKELY(FApp::CanEverRender()) )
	{
		const bool bIsLinearSpace = !bUseGammaCorrection;
		const EPixelFormat requestedFormat = FSlateApplication::Get().GetRenderer()->GetSlateRecommendedColorFormat();

		UTextureRenderTarget2D* RenderTarget = NewObject<UTextureRenderTarget2D>();
		RenderTarget->Filter = InFilter;
		RenderTarget->ClearColor = FLinearColor::Transparent;
		RenderTarget->SRGB = bIsLinearSpace;
		RenderTarget->TargetGamma = 1;
		RenderTarget->InitCustomFormat(FMath::FloorToInt32(DrawSize.X), FMath::FloorToInt32(DrawSize.Y), requestedFormat, bIsLinearSpace);
		RenderTarget->UpdateResourceImmediate(true);

		return RenderTarget;
	}

	return nullptr;
}

void FWidgetRenderer::DrawWidget(FRenderTarget* RenderTarget, const TSharedRef<SWidget>& Widget, FVector2D DrawSize, float DeltaTime, bool bDeferRenderTargetUpdate)
{
	DrawWidget(RenderTarget, Widget, 1.f, DrawSize, DeltaTime, bDeferRenderTargetUpdate);
}

void FWidgetRenderer::DrawWidget(UTextureRenderTarget2D* RenderTarget, const TSharedRef<SWidget>& Widget, FVector2D DrawSize, float DeltaTime, bool bDeferRenderTargetUpdate)
{
	DrawWidget(RenderTarget->GameThread_GetRenderTargetResource(), Widget, DrawSize, DeltaTime, bDeferRenderTargetUpdate);
}

void FWidgetRenderer::DrawWidget(
	FRenderTarget* RenderTarget,
	const TSharedRef<SWidget>& Widget,
	float Scale,
	FVector2D DrawSize,
	float DeltaTime,
	bool bDeferRenderTargetUpdate)
{
	TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(DrawSize);
	TUniquePtr<FHittestGrid> HitTestGrid = MakeUnique<FHittestGrid>();

	TSharedPtr<SWidget> OldParent = Widget->GetParentWidget();
	Window->SetContent(Widget);
	Window->Resize(FVector2f(DrawSize));

	DrawWindow(RenderTarget, *HitTestGrid, Window, Scale, DrawSize, DeltaTime, bDeferRenderTargetUpdate);

	// Calling Window->SetContent will set Widget's parent to the Window, so we need to reset to the original parent.
	// A better solution would be to have a way to render widgets without assigning them to a widget first.
	if (OldParent.IsValid())
	{
		Widget->AssignParentWidget(OldParent);
	}
}

void FWidgetRenderer::DrawWidget(
	UTextureRenderTarget2D* RenderTarget,
	const TSharedRef<SWidget>& Widget,
	float Scale,
	FVector2D DrawSize,
	float DeltaTime,
	bool bDeferRenderTargetUpdate)
{
	DrawWidget(RenderTarget->GameThread_GetRenderTargetResource(), Widget, Scale, DrawSize, DeltaTime, bDeferRenderTargetUpdate);
}

void FWidgetRenderer::DrawWindow(
	FRenderTarget* RenderTarget,
	FHittestGrid& HitTestGrid,
	TSharedRef<SWindow> Window,
	float Scale,
	FVector2D DrawSize,
	float DeltaTime,
	bool bDeferRenderTargetUpdate)
{
	FGeometry WindowGeometry = FGeometry::MakeRoot(FVector2f(DrawSize * (1.0f / Scale)), FSlateLayoutTransform(Scale));

	DrawWindow
	(
		RenderTarget,
		HitTestGrid,
		Window,
		WindowGeometry,
		WindowGeometry.GetLayoutBoundingRect(),
		DeltaTime,
		bDeferRenderTargetUpdate
	);
}

void FWidgetRenderer::DrawWindow(
	UTextureRenderTarget2D* RenderTarget,
	FHittestGrid& HitTestGrid,
	TSharedRef<SWindow> Window,
	float Scale,
	FVector2D DrawSize,
	float DeltaTime,
	bool bDeferRenderTargetUpdate)
{
	DrawWindow(RenderTarget->GameThread_GetRenderTargetResource(), HitTestGrid, Window, Scale, DrawSize, DeltaTime, bDeferRenderTargetUpdate);
}

void FWidgetRenderer::DrawWindow(
	FRenderTarget* RenderTarget,
	FHittestGrid& HitTestGrid,
	TSharedRef<SWindow> Window,
	FGeometry WindowGeometry,
	FSlateRect WindowClipRect,
	float DeltaTime,
	bool bDeferRenderTargetUpdate)
{
	FPaintArgs PaintArgs(nullptr, HitTestGrid, FVector2f::ZeroVector, FApp::GetCurrentTime(), DeltaTime);
	DrawWindow(PaintArgs, RenderTarget, Window, WindowGeometry, WindowClipRect, DeltaTime, bDeferRenderTargetUpdate);
}

void FWidgetRenderer::DrawWindow(
	UTextureRenderTarget2D* RenderTarget,
	FHittestGrid& HitTestGrid,
	TSharedRef<SWindow> Window,
	FGeometry WindowGeometry,
	FSlateRect WindowClipRect,
	float DeltaTime,
	bool bDeferRenderTargetUpdate)
{
	DrawWindow(RenderTarget->GameThread_GetRenderTargetResource(), HitTestGrid, Window, WindowGeometry, WindowClipRect, DeltaTime, bDeferRenderTargetUpdate);
}

void FWidgetRenderer::DrawWindow(
	const FPaintArgs& PaintArgs,
	FRenderTarget* RenderTarget,
	TSharedRef<SWindow> Window,
	FGeometry WindowGeometry,
	FSlateRect WindowClipRect,
	float DeltaTime,
	bool bDeferRenderTargetUpdate)
{
#if !UE_SERVER
	FSlateRenderer* MainSlateRenderer = FSlateApplication::Get().GetRenderer();
	FScopeLock ScopeLock(MainSlateRenderer->GetResourceCriticalSection());

	if (LIKELY(EnsureSlateRenderer()))
	{
		if (bPrepassNeeded)
		{
			// Ticking can cause geometry changes.  Recompute
			Window->SlatePrepass(WindowGeometry.Scale);
		}

		PaintArgs.GetHittestGrid().SetHittestArea(WindowClipRect.GetTopLeft(), WindowClipRect.GetSize());

		if (bClearHitTestGrid)
		{
			// Prepare the test grid 
			PaintArgs.GetHittestGrid().Clear();
		}

		{
			// Get the free buffer & add our virtual window
			ISlate3DRenderer::FScopedAcquireDrawBuffer ScopedDrawBuffer{ *Renderer, bDeferRenderTargetUpdate };
			FSlateWindowElementList& WindowElementList = ScopedDrawBuffer.GetDrawBuffer().AddWindowElementList(Window);

			// Paint the window
			int32 MaxLayerId = Window->Paint(
				PaintArgs,
				WindowGeometry, WindowClipRect,
				WindowElementList,
				0,
				FWidgetStyle(),
				Window->IsEnabled());

			//MaxLayerId = WindowElementList.PaintDeferred(MaxLayerId);
			DeferredPaints = WindowElementList.GetDeferredPaintList();

			Renderer->DrawWindow_GameThread(ScopedDrawBuffer.GetDrawBuffer());

			ScopedDrawBuffer.GetDrawBuffer().ViewOffset = FVector2f(ViewOffset);

			FRenderThreadUpdateContext RenderThreadUpdateContext =
			{
				&(ScopedDrawBuffer.GetDrawBuffer()),
				(FApp::GetCurrentTime() - GStartTime),
				static_cast<float>(FApp::GetDeltaTime()),
				(FPlatformTime::Seconds() - GStartTime),
				static_cast<float>(FApp::GetDeltaTime()),
				RenderTarget,
				Renderer.Get(),
				bClearTarget
			};

			MainSlateRenderer->AddWidgetRendererUpdate(RenderThreadUpdateContext, bDeferRenderTargetUpdate);
		}
	}
#endif // !UE_SERVER
}

void FWidgetRenderer::DrawWindow(
	const FPaintArgs& PaintArgs,
	UTextureRenderTarget2D* RenderTarget,
	TSharedRef<SWindow> Window,
	FGeometry WindowGeometry,
	FSlateRect WindowClipRect,
	float DeltaTime,
	bool bDeferRenderTargetUpdate)
{
	DrawWindow(PaintArgs, RenderTarget->GameThread_GetRenderTargetResource(), Window, WindowGeometry, WindowClipRect, DeltaTime, bDeferRenderTargetUpdate);
}

bool FWidgetRenderer::DrawInvalidationRoot(TSharedRef<SVirtualWindow>& VirtualWindow, UTextureRenderTarget2D* RenderTarget, FSlateInvalidationRoot& Root, const FSlateInvalidationContext& Context, bool bDeferRenderTargetUpdate)
{
	bool bRepaintedWidgets = false;
#if !UE_SERVER
	FSlateRenderer* MainSlateRenderer = FSlateApplication::Get().GetRenderer();
	FScopeLock ScopeLock(MainSlateRenderer->GetResourceCriticalSection());


	if (LIKELY(EnsureSlateRenderer()))
	{

		if (bPrepassNeeded)
		{
			VirtualWindow->ProcessWindowInvalidation();
			VirtualWindow->SlatePrepass(Context.LayoutScaleMultiplier);
		}

		// Need to set a new window element list so make a copy
		FSlateInvalidationContext ContextCopy = Context;
		ContextCopy.ViewOffset = FVector2f(ViewOffset);

		{
			// Get the free buffer & add our virtual window
			ISlate3DRenderer::FScopedAcquireDrawBuffer ScopedDrawBuffer{ *Renderer, bDeferRenderTargetUpdate };
			FSlateWindowElementList& WindowElementList = ScopedDrawBuffer.GetDrawBuffer().AddWindowElementList(VirtualWindow);

			// Populates cached element data lists using the provide invalidation root
			ContextCopy.WindowElementList = &WindowElementList;
			FSlateInvalidationResult Result = Root.PaintInvalidationRoot(ContextCopy);

			if (Result.bRepaintedWidgets)
			{
				DeferredPaints = WindowElementList.GetDeferredPaintList();

				Renderer->DrawWindow_GameThread(ScopedDrawBuffer.GetDrawBuffer());

				ScopedDrawBuffer.GetDrawBuffer().ViewOffset = Result.ViewOffset;

				FRenderThreadUpdateContext RenderThreadUpdateContext =
				{
					&(ScopedDrawBuffer.GetDrawBuffer()),
					(FApp::GetCurrentTime() - GStartTime),
					static_cast<float>(FApp::GetDeltaTime()),
					(FPlatformTime::Seconds() - GStartTime),
					static_cast<float>(FApp::GetDeltaTime()),
					static_cast<FRenderTarget*>(RenderTarget->GameThread_GetRenderTargetResource()),
					Renderer.Get(),
					bClearTarget
				};

				bRepaintedWidgets = Result.bRepaintedWidgets;
				FSlateApplication::Get().GetRenderer()->AddWidgetRendererUpdate(RenderThreadUpdateContext, bDeferRenderTargetUpdate);


				// Any deferred painted elements of the retainer should be drawn directly by the main renderer, not rendered into the render target,
				// as most of those sorts of things will break the rendering rect, things like tooltips, and popup menus.
				for (auto& DeferredPaint : DeferredPaints)
				{
					Context.WindowElementList->QueueDeferredPainting(DeferredPaint->Copy(*Context.PaintArgs));
				}
			}
			else
			{
				WindowElementList.ResetElementList();
			}
		}
	}
#endif // !UE_SERVER

	return bRepaintedWidgets;
}

bool FWidgetRenderer::DrawInvalidationRoot(TSharedRef<SVirtualWindow>& VirtualWindow, UTextureRenderTarget2D* RenderTarget, FPaintArgs PaintArgs, float DrawScale, FVector2D DrawSize, bool bDeferRenderTargetUpdate)
{
	{
		const bool bIsInvalidationRoot = VirtualWindow->Advanced_IsInvalidationRoot();
		ensure(bIsInvalidationRoot);
		if (!bIsInvalidationRoot)
		{
			return false;
		}
	}

	bool bRepaintedWidgets = false;
#if !UE_SERVER
	FSlateRenderer* MainSlateRenderer = FSlateApplication::Get().GetRenderer();
	FScopeLock ScopeLock(MainSlateRenderer->GetResourceCriticalSection());

	if (LIKELY(EnsureSlateRenderer()))
	{
		if (bPrepassNeeded)
		{
			VirtualWindow->ProcessWindowInvalidation();
			VirtualWindow->SlatePrepass(DrawScale);
		}

		{
			FGeometry WindowGeometry = FGeometry::MakeRoot(FVector2f(DrawSize * (1 / DrawScale)),FSlateLayoutTransform(DrawScale));
			PaintArgs.GetHittestGrid().SetHittestArea(WindowGeometry.GetLayoutBoundingRect().GetTopLeft(), WindowGeometry.GetLayoutBoundingRect().GetSize());
		}

		{
			// Get the free buffer & add our virtual window
			ISlate3DRenderer::FScopedAcquireDrawBuffer ScopedDrawBuffer{ *Renderer, bDeferRenderTargetUpdate };
			FSlateWindowElementList& WindowElementList = ScopedDrawBuffer.GetDrawBuffer().AddWindowElementList(VirtualWindow);

			// Populates cached element data lists using the provide invalidation root
			FWidgetStyle InitialWidgetStyle;
			FSlateInvalidationContext InvalidationContext(WindowElementList, InitialWidgetStyle);
			InvalidationContext.bParentEnabled = true;
			InvalidationContext.bAllowFastPathUpdate = true;
			InvalidationContext.LayoutScaleMultiplier = DrawScale;
			InvalidationContext.PaintArgs = &PaintArgs;
			InvalidationContext.IncomingLayerId = 0;
			InvalidationContext.CullingRect = VirtualWindow->GetClippingRectangleInWindow();

			FSlateInvalidationResult Result = VirtualWindow->PaintInvalidationRoot(InvalidationContext);
			if (Result.bRepaintedWidgets)
			{
				DeferredPaints = WindowElementList.GetDeferredPaintList();

				Renderer->DrawWindow_GameThread(ScopedDrawBuffer.GetDrawBuffer());

				ScopedDrawBuffer.GetDrawBuffer().ViewOffset = Result.ViewOffset;

				FRenderThreadUpdateContext RenderThreadUpdateContext =
				{
					&(ScopedDrawBuffer.GetDrawBuffer()),
					(FApp::GetCurrentTime() - GStartTime),
					static_cast<float>(FApp::GetDeltaTime()),
					(FPlatformTime::Seconds() - GStartTime),
					static_cast<float>(FApp::GetDeltaTime()),
					static_cast<FRenderTarget*>(RenderTarget->GameThread_GetRenderTargetResource()),
					Renderer.Get(),
					bClearTarget
				};

				bRepaintedWidgets = Result.bRepaintedWidgets;
				FSlateApplication::Get().GetRenderer()->AddWidgetRendererUpdate(RenderThreadUpdateContext, bDeferRenderTargetUpdate);


				// Any deferred painted elements of the retainer should be drawn directly by the main renderer, not rendered into the render target,
				// as most of those sorts of things will break the rendering rect, things like tooltips, and popup menus.
				for (auto& DeferredPaint : DeferredPaints)
				{
					InvalidationContext.WindowElementList->QueueDeferredPainting(DeferredPaint->Copy(*InvalidationContext.PaintArgs));
				}
			}
			else
			{
				WindowElementList.ResetElementList();
			}
		}
	}
#endif // !UE_SERVER

	return bRepaintedWidgets;
}

