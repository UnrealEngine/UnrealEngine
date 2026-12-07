// Copyright Epic Games, Inc. All Rights Reserved.

// Window and rendering: a platform window, the RHI, the rendering thread and a viewport that is cleared and
// presented every frame. Nothing here needs Engine, Slate or the renderer.
//
// Included by the main cpp of a host whose module depends on ApplicationCore, RHI and RenderCore. The host adds
// GetRenderSteps() to its loop and requires Steps::Viewport. Closing the window requests exit. Drawing with shaders
// also takes MainLoopShaderSteps.inl.

#pragma once

#include "GenericPlatform/GenericApplication.h"
#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "GenericPlatform/GenericWindow.h"
#include "GenericPlatform/GenericWindowDefinition.h"
#include "HAL/PlatformApplicationMisc.h"
#include "MainLoop.h"
#include "MainLoopStepIds.h"
#include "MainLoopWindowSettings.h"
#include "Misc/App.h"
#include "PipelineStateCache.h"
#include "PixelFormat.h"
#include "RenderFrameBoundary.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "RHICommandList.h"
#include "Stats/ThreadIdleStats.h"
#include "Templates/Function.h"

namespace UE::MainLoop
{

// Published by the PlatformApplication step under its id.
struct FRenderWindow
{
	FWindowSettings Settings;
	TSharedPtr<GenericApplication> Application;
	TSharedPtr<FGenericWindow> Window;
	FViewportRHIRef Viewport;
	FIntPoint ViewportSize = FIntPoint::ZeroValue;
};

static FRenderWindow& GetRenderWindow(FContext& Context)
{
	return *Context.Find<FRenderWindow>(Steps::PlatformApplication);
}

class FRenderWindowMessageHandler : public FGenericApplicationMessageHandler
{
public:
	explicit FRenderWindowMessageHandler(FContext& InContext)
		: Context(InContext)
	{
	}

	virtual void OnWindowClose(const TSharedRef<FGenericWindow>&) override
	{
		Context.RequestExit(TEXT("Window closed"));
	}

	// The platform drops the system commands that move and size a window otherwise.
	virtual bool ShouldProcessUserInputMessages(const TSharedPtr<FGenericWindow>&) const override
	{
		return true;
	}

	virtual bool OnSizeChanged(const TSharedRef<FGenericWindow>&, const int32 Width, const int32 Height, bool) override
	{
		if (Width > 0 && Height > 0)
		{
			GetRenderWindow(Context).Settings.Size = { Width, Height };
		}
		return true;
	}

private:
	FContext& Context;
};

// No window and nothing to present with -nullrhi and friends, as in the engine.
static bool CanRender(const FContext&)
{
	return FApp::CanEverRender();
}

static void InitPlatformApplicationStep(FContext& Context)
{
	FRenderWindow& RenderWindow = Context.Add<FRenderWindow>(Steps::PlatformApplication);
	if (const FWindowSettings* Settings = Context.Find<FWindowSettings>(Steps::WindowSettings))
	{
		RenderWindow.Settings = *Settings;
	}
	RenderWindow.Application = MakeShareable(FPlatformApplicationMisc::CreateApplication());
	RenderWindow.Application->SetMessageHandler(MakeShared<FRenderWindowMessageHandler>(Context));
}

static void ExitPlatformApplicationStep(FContext& Context)
{
	FRenderWindow& RenderWindow = GetRenderWindow(Context);
	RenderWindow.Application->DestroyApplication();
	RenderWindow.Application.Reset();
}

static void InitWindowStep(FContext& Context)
{
	FRenderWindow& RenderWindow = GetRenderWindow(Context);

	TSharedRef<FGenericWindowDefinition> Definition = MakeShared<FGenericWindowDefinition>();
	Definition->WidthDesiredOnScreen = float(RenderWindow.Settings.Size.X);
	Definition->HeightDesiredOnScreen = float(RenderWindow.Settings.Size.Y);
	Definition->Title = RenderWindow.Settings.Title;
	Definition->HasOSWindowBorder = true;
	Definition->AppearsInTaskbar = true;
	Definition->AcceptsInput = true;
	Definition->ActivationPolicy = EWindowActivationPolicy::Always;
	Definition->FocusWhenFirstShown = true;
	Definition->HasCloseButton = true;
	Definition->SupportsMinimize = true;
	Definition->SupportsMaximize = true;
	Definition->HasSizingFrame = true;
	Definition->IsRegularWindow = true;
	Definition->Opacity = 1.0f;

	FDisplayMetrics DisplayMetrics;
	FDisplayMetrics::RebuildDisplayMetrics(DisplayMetrics);
	const FPlatformRect& WorkArea = DisplayMetrics.PrimaryDisplayWorkAreaRect;
	Definition->XDesiredPositionOnScreen = float((WorkArea.Left + WorkArea.Right - RenderWindow.Settings.Size.X) / 2);
	Definition->YDesiredPositionOnScreen = float((WorkArea.Top + WorkArea.Bottom - RenderWindow.Settings.Size.Y) / 2);

	RenderWindow.Window = RenderWindow.Application->MakeWindow();
	RenderWindow.Application->InitializeWindow(RenderWindow.Window.ToSharedRef(), Definition, nullptr, true);
	RenderWindow.Window->Show();
}

static void PumpWindowMessagesStep(FContext& Context)
{
	GenericApplication& Application = *GetRenderWindow(Context).Application;
	const float DeltaTime = float(FApp::GetDeltaTime());
	FPlatformApplicationMisc::PumpMessages(true);
	Application.PumpMessages(DeltaTime);
	// Messages that arrive while the game thread waits for the render thread are deferred to here.
	Application.ProcessDeferredEvents(DeltaTime);
}

static void ExitWindowStep(FContext& Context)
{
	FRenderWindow& RenderWindow = GetRenderWindow(Context);
	RenderWindow.Window->Destroy();
	RenderWindow.Window.Reset();
}

static void InitDynamicRHIStep(FContext&)
{
	RHIInit(false);
}

static void ExitDynamicRHIStep(FContext&)
{
	RHIExit();
}

static void InitPipelineStateCacheStep(FContext&)
{
	PipelineStateCache::Init();
}

static void ExitPipelineStateCacheStep(FContext&)
{
	PipelineStateCache::WaitForAllTasks();
}

static void PostInitDynamicRHIStep(FContext&)
{
	TArray<uint32> PixelFormatByteWidth;
	PixelFormatByteWidth.Reserve(PF_MAX);
	for (const FPixelFormatInfo& Format : GPixelFormats)
	{
		PixelFormatByteWidth.Add(Format.BlockBytes);
	}
	RHIPostInit(PixelFormatByteWidth);
}

static void InitRenderingThreadStep(FContext&)
{
	GUseThreadedRendering = FPlatformMisc::UseRenderThread();
	InitRenderingThread();
}

static void ExitRenderingThreadStep(FContext&)
{
	ShutdownRenderingThread();
}

static void InitViewportStep(FContext& Context)
{
	FRenderWindow& RenderWindow = GetRenderWindow(Context);
	const FWindowSettings& Settings = RenderWindow.Settings;
	RenderWindow.Viewport = RHICreateViewport(FRHIViewportCreateDesc(RenderWindow.Window->GetOSWindowHandle(), Settings.Size, Settings.PixelFormat, false, {}));
	RenderWindow.ViewportSize = Settings.Size;
}

static void ResizeViewport(FRenderWindow& RenderWindow)
{
	const FWindowSettings& Settings = RenderWindow.Settings;
	FlushRenderingCommands();
	RHIResizeViewport(RenderWindow.Viewport, Settings.Size.X, Settings.Size.Y, false, Settings.PixelFormat);
	RenderWindow.ViewportSize = Settings.Size;
}

static void PresentViewportStep(FContext& Context)
{
	FRenderWindow& RenderWindow = GetRenderWindow(Context);
	if (RenderWindow.ViewportSize != RenderWindow.Settings.Size)
	{
		ResizeViewport(RenderWindow);
	}
	RHITick(float(FApp::GetDeltaTime()));
	ENQUEUE_RENDER_COMMAND(MainLoopPresentViewport)(
		[Viewport = RenderWindow.Viewport, bLockToVsync = RenderWindow.Settings.bLockToVsync, &Draw = RenderWindow.Settings.Draw, FrameCounter = GFrameCounter](FRHICommandListImmediate& RHICmdList)
		{
			GFrameCounterRenderThread = FrameCounter;
			UE::RenderCore::BeginFrameRenderThread(RHICmdList, FrameCounter);
			// BeginFrameRenderThread ended the critical path; drawing is on it again, as the scene renderer marks it in the engine.
			UE::Stats::FThreadIdleStats::BeginCriticalPath();
			FTextureRHIRef BackBuffer = RHIGetViewportBackBuffer(Viewport);
			RHICmdList.Transition(FRHITransitionInfo(BackBuffer, ERHIAccess::Unknown, ERHIAccess::RTV));
			RHICmdList.BeginRenderPass(FRHIRenderPassInfo(BackBuffer, ERenderTargetActions::Clear_Store), TEXT("MainLoopViewport"));
			if (Draw)
			{
				Draw(RHICmdList);
			}
			RHICmdList.EndRenderPass();
			RHICmdList.Transition(FRHITransitionInfo(BackBuffer, ERHIAccess::RTV, ERHIAccess::Present));
			RHICmdList.EndDrawingViewport(Viewport, FRHIPresentArgs(true, bLockToVsync));
			UE::RenderCore::EndFrameRenderThread(RHICmdList, FrameCounter);
		});
	FFrameEndSync::Sync(FFrameEndSync::EFlushMode::EndFrame);
}

static void ExitViewportStep(FContext& Context)
{
	FlushRenderingCommands();
	GetRenderWindow(Context).Viewport.SafeRelease();
	FlushRenderingCommands();
}

// The rendering thread stops before the modules shut down and the RHI goes between the thread pools and the task
// graph, the order the engine exits in.
static const FStep GRenderSteps[] =
{
	{ .Id = Steps::PlatformApplication, .Function = InitPlatformApplicationStep, .After = { Steps::ApplicationInit, Steps::Config } },
	{ .Id = Steps::Window, .Function = InitWindowStep, .Condition = CanRender, .Requires = { Steps::PlatformApplication } },
	{ .Id = Steps::DynamicRHI, .Function = InitDynamicRHIStep, .After = { Steps::Window, Steps::Config, Steps::ConsoleVariables } },
	{ .Id = Steps::PipelineStateCache, .Function = InitPipelineStateCacheStep, .Requires = { Steps::DynamicRHI } },
	{ .Id = Steps::DynamicRHIPostInit, .Function = PostInitDynamicRHIStep, .Requires = { Steps::DynamicRHI }, .After = { Steps::PipelineStateCache } },
	{ .Id = Steps::RenderingThread, .Function = InitRenderingThreadStep, .Requires = { Steps::PipelineStateCache, Steps::DynamicRHIPostInit } },
	{ .Id = Steps::Viewport, .Function = InitViewportStep, .Condition = CanRender, .Requires = { Steps::Window, Steps::RenderingThread } },

	{ .Id = Steps::Window, .Phase = EPhase::Update, .Function = PumpWindowMessagesStep, .Condition = CanRender, .After = { Steps::Time }, .Before = { Steps::CoreTicker } },
	{ .Id = Steps::Viewport, .Phase = EPhase::Update, .Function = PresentViewportStep, .Condition = CanRender, .After = { Steps::CoreTicker, Steps::TaskGraph }, .Before = { Steps::EndFrame } },

	{ .Id = Steps::Viewport, .Phase = EPhase::Exit, .Function = ExitViewportStep, .Condition = CanRender, .Before = { Steps::PipelineStateCache } },
	{ .Id = Steps::PipelineStateCache, .Phase = EPhase::Exit, .Function = ExitPipelineStateCacheStep, .Before = { Steps::RenderingThread } },
	{ .Id = Steps::RenderingThread, .Phase = EPhase::Exit, .Function = ExitRenderingThreadStep, .Before = { Steps::Modules } },
	{ .Id = Steps::DynamicRHI, .Phase = EPhase::Exit, .Function = ExitDynamicRHIStep, .After = { Steps::RenderingThread, Steps::ThreadPools }, .Before = { Steps::TaskGraph } },
	{ .Id = Steps::Window, .Phase = EPhase::Exit, .Function = ExitWindowStep, .Condition = CanRender, .After = { Steps::DynamicRHI } },
	{ .Id = Steps::PlatformApplication, .Phase = EPhase::Exit, .Function = ExitPlatformApplicationStep, .After = { Steps::Window } },
};

static TConstArrayView<FStep> GetRenderSteps()
{
	return GRenderSteps;
}

} // namespace UE::MainLoop
