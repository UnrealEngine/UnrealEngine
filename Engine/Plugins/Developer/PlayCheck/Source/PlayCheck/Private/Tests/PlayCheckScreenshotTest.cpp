// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "ClearQuad.h"
#include "Engine/CanvasRenderTarget2D.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "PlayCheckFrameRows.h"
#include "PlayCheckReadbackRing.h"
#include "PlayCheckScreenshots.h"
#include "PlayCheckWindowFrameReader.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "RHICommandList.h"
#include "RHIResources.h"
#include "Slate/SceneViewport.h"
#include "Templates/PointerVariants.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

// FPlayCheckScreenshots against viewports, render targets and a window the tests make themselves: nothing plays. A test
// viewport is drawn by hand, bracketed as FViewport::Draw brackets a draw, with the service told of it where the engine
// tells it.
namespace PlayCheckScreenshotTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

	bool HasGpu()
	{
		return GDynamicRHI != nullptr && !GUsingNullRHI && FApp::CanEverRender();
	}

	FString PngPathOf(const TCHAR* const Leaf)
	{
		return FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("PlayCheckScreenshot") / Leaf);
	}

	// A game viewport client with a viewport of its own, in no world; its window is the one Widget is in.
	struct FTestViewport
	{
		TStrongObjectPtr<UGameViewportClient> Client;
		TSharedPtr<FSceneViewport> Viewport;

		explicit FTestViewport(const TSharedPtr<SViewport>& Widget = nullptr, const FIntPoint Size = FIntPoint::ZeroValue)
		{
			Client.Reset(NewObject<UGameViewportClient>(GEngine));
			Viewport = FSceneViewport::Create(TStrongPtrVariant<FViewportClient>(Client.Get()), Widget);
			Client->Viewport = Viewport.Get();
			if (Size != FIntPoint::ZeroValue)
			{
				Viewport->SetInitialSize(Size);
			}
		}

		~FTestViewport()
		{
			Client->Viewport = nullptr;
			// The viewport holds its client, so it goes first.
			Viewport.Reset();
			Client.Reset();
		}

		// One draw that leaves the viewport's render target all Fill.
		void Draw(FPlayCheckScreenshots& Service, const FLinearColor& Fill) const
		{
			Viewport->EnqueueBeginRenderFrame();
			ENQUEUE_RENDER_COMMAND(PlayCheckScreenshotTestFill)(
				[Target = Viewport.Get(), Fill](FRHICommandListImmediate& RHICmdList)
				{
					FRHITexture* const Texture = Target->GetRenderTargetTexture();
					const FIntPoint Size = Texture->GetSizeXY();
					RHICmdList.Transition(FRHITransitionInfo(Texture, ERHIAccess::Unknown, ERHIAccess::RTV));
					const FRHIRenderPassInfo PassInfo(Texture, ERenderTargetActions::DontLoad_Store);
					RHICmdList.BeginRenderPass(PassInfo, TEXT("PlayCheckScreenshotTestFill"));
					RHICmdList.SetViewport(0.0f, 0.0f, 0.0f, static_cast<float>(Size.X), static_cast<float>(Size.Y), 1.0f);
					DrawClearQuad(RHICmdList, Fill);
					RHICmdList.EndRenderPass();
				});
			Service.HandleViewportRendered(Viewport.Get());
			Viewport->EnqueueEndRenderFrame();
		}
	};

	// A game world of the test's own, for its clocks.
	struct FTestWorld
	{
		UWorld* World = nullptr;

		FTestWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false);
			check(World);
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		}

		~FTestWorld()
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(/*bInformEngineOfWorld=*/false);
		}
	};

	// A render target all Clear. Linear unless its format is the sRGB one, as the engine's own makers leave it.
	TStrongObjectPtr<UTextureRenderTarget2D> MakeTarget(const FIntPoint Size, const ETextureRenderTargetFormat Format, const FLinearColor& Clear)
	{
		TStrongObjectPtr<UTextureRenderTarget2D> Target(NewObject<UTextureRenderTarget2D>(GetTransientPackage()));
		Target->RenderTargetFormat = Format;
		Target->bForceLinearGamma = Format != RTF_RGBA8_SRGB;
		Target->ClearColor = Clear;
		Target->InitAutoFormat(Size.X, Size.Y);
		Target->UpdateResourceImmediate(/*bClearRenderTarget=*/true);
		return Target;
	}

	TFuture<FPlayCheckScreenshot> AskTarget(FPlayCheckScreenshots& Service, UTextureRenderTarget2D* const Target, const TCHAR* const Leaf,
		const double TimeoutSeconds = 30.0)
	{
		FPlayCheckScreenshotRequest Request;
		Request.Source = EPlayCheckScreenshotSource::RenderTarget;
		Request.RenderTarget = Target;
		Request.PngPath = PngPathOf(Leaf);
		Request.TimeoutSeconds = TimeoutSeconds;
		return Service.Request(Request);
	}

	// Ticks Service as engine frames would until Future has its result; false when it has none after TimeoutSeconds.
	bool Pump(FPlayCheckScreenshots& Service, const TFuture<FPlayCheckScreenshot>& Future, const double TimeoutSeconds)
	{
		const double DeadlineSeconds = FPlatformTime::Seconds() + TimeoutSeconds;
		while (!Future.IsReady() && FPlatformTime::Seconds() < DeadlineSeconds)
		{
			Service.Tick();
			FlushRenderingCommands();
			FPlatformProcess::SleepNoStats(0.001f);
		}
		return Future.IsReady();
	}

	// The future's result, or a failed check and a result saying so: no check waits on a future.
	FPlayCheckScreenshot ResultOf(FAutomationTestBase& Test, const TCHAR* const What, const TFuture<FPlayCheckScreenshot>& Future)
	{
		if (!Test.TestTrue(FString::Printf(TEXT("%s has its result"), What), Future.IsReady()))
		{
			FPlayCheckScreenshot None;
			None.Error = TEXT("(no result)");
			return None;
		}
		return Future.Get();
	}

	// A result with an Error names no frame: every clock and the size keep their sentinels.
	void CheckNamesNoFrame(FAutomationTestBase& Test, const TCHAR* const What, const FPlayCheckScreenshot& Shot)
	{
		Test.TestTrue(FString::Printf(TEXT("%s failed (%s)"), What, *Shot.Error), !Shot.IsOk());
		Test.TestTrue(FString::Printf(TEXT("%s names no engine frame, clock or size (frame %lld, wall %f, world %f/%d/%f, %dx%d)"), What, Shot.EngineFrame,
			Shot.WallClockSeconds, Shot.WorldElapsedTime, Shot.WorldTickCounter, Shot.WorldTimeSeconds, Shot.Size.X, Shot.Size.Y),
			Shot.EngineFrame == -1 && Shot.WallClockSeconds == -1.0 && Shot.WorldElapsedTime == -1.0 && Shot.WorldTickCounter == -1
			&& Shot.WorldTimeSeconds == -1.0 && Shot.Size == FIntPoint::ZeroValue);
	}

	bool IsClose(const FColor A, const FColor B)
	{
		constexpr int32 Tolerance = 3;
		return FMath::Abs(A.R - B.R) <= Tolerance && FMath::Abs(A.G - B.G) <= Tolerance && FMath::Abs(A.B - B.B) <= Tolerance
			&& FMath::Abs(A.A - B.A) <= Tolerance;
	}

	// The PNG at Path is Size and Expected at its centre and, with bToTheCorners, at its first and last pixel; otherwise a
	// quarter in from them, clear of a window's border.
	void CheckPng(FAutomationTestBase& Test, const FString& Path, const FIntPoint Size, const FColor Expected, const bool bToTheCorners)
	{
		TArray<uint8> File;
		if (!Test.TestTrue(FString::Printf(TEXT("%s was written"), *Path), FFileHelper::LoadFileToArray(File, *Path)))
		{
			return;
		}
		IImageWrapperModule& ImageWrapperModule = FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
		const TSharedPtr<IImageWrapper> Reader = ImageWrapperModule.CreateImageWrapper(EImageFormat::PNG);
		TArray64<uint8> Raw;
		if (!Test.TestTrue(TEXT("the PNG decodes"), Reader.IsValid() && Reader->SetCompressed(File.GetData(), File.Num())
			&& Reader->GetRaw(ERGBFormat::BGRA, 8, Raw)))
		{
			return;
		}
		const FIntPoint PngSize(static_cast<int32>(Reader->GetWidth()), static_cast<int32>(Reader->GetHeight()));
		if (!Test.TestEqual(TEXT("the PNG has its source's size"), PngSize, Size) || Size.X <= 0 || Size.Y <= 0
			|| Raw.Num() != static_cast<int64>(Size.X) * Size.Y * 4)
		{
			return;
		}
		const FIntPoint Inset = bToTheCorners ? FIntPoint::ZeroValue : FIntPoint(Size.X / 4, Size.Y / 4);
		const FIntPoint Probes[] = { Inset, FIntPoint(Size.X / 2, Size.Y / 2), FIntPoint(Size.X - 1, Size.Y - 1) - Inset };
		for (const FIntPoint& Probe : Probes)
		{
			FColor Pixel;
			FMemory::Memcpy(&Pixel, Raw.GetData() + (static_cast<int64>(Probe.Y) * Size.X + Probe.X) * 4, 4);
			Test.TestTrue(FString::Printf(TEXT("%s pixel %d,%d is %s, drawn as %s"), *FPaths::GetCleanFilename(Path), Probe.X, Probe.Y, *Pixel.ToString(),
				*Expected.ToString()), IsClose(Pixel, Expected));
		}
	}

	// A ring of the test's own for a service to borrow.
	TSharedRef<FPlayCheckReadbackRing, ESPMode::ThreadSafe> MakeRing(const int32 Depth)
	{
		FPlayCheckReadbackRingConfig Config;
		Config.Name = TEXT("PlayCheckScreenshotTest");
		Config.Depth = Depth;
		return FPlayCheckReadbackRing::Create(Config);
	}

	// A shown window whose viewport is under one colour of UI, with a service that is told of its viewport's draw before
	// Slate draws each engine frame, as a played viewport's draw precedes its window's.
	struct FWindowShot
	{
		TSharedPtr<SWindow> Window;
		TSharedPtr<SViewport> Widget;
		TUniquePtr<FTestViewport> Viewport;
		TUniquePtr<FPlayCheckScreenshots> Service;
		TFuture<FPlayCheckScreenshot> Future;
		FDelegateHandle PreTickHandle;
		FString PngPath;
		int32 FramesShown = 0;
		double DeadlineSeconds = 0.0;

		void Destroy()
		{
			if (FSlateApplication::IsInitialized())
			{
				FSlateApplication::Get().OnPreTick().Remove(PreTickHandle);
			}
			Service.Reset();
			Viewport.Reset();
			if (Window.IsValid())
			{
				Window->RequestDestroyWindow();
				Window.Reset();
			}
		}
	};

	// A request made in one engine frame, drawn in a later one and completed in a later one still.
	struct FSpanShot
	{
		TUniquePtr<FTestViewport> Viewport;
		TUniquePtr<FPlayCheckScreenshots> Service;
		TFuture<FPlayCheckScreenshot> Future;
		uint64 RequestFrame = 0;
		uint64 DrawFrame = 0;
		double DeadlineSeconds = 0.0;
	};
}

// A request that names nothing to read, or a render target that cannot be read, is answered at once with the reason and
// takes no readback slot. Requests still waiting when the service shuts down are answered then, and one made from such an
// answer is refused by the service, which is still there to ask.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckScreenshotRefusalTest, "PlayCheck.Screenshot.RefusesWhatNamesNoSource", PlayCheckScreenshotTest::Flags)

bool FPlayCheckScreenshotRefusalTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckScreenshotTest;
	const TSharedRef<FPlayCheckReadbackRing, ESPMode::ThreadSafe> Ring = MakeRing(2);
	TUniquePtr<FPlayCheckScreenshots> Service = MakeUnique<FPlayCheckScreenshots>(Ring);
	FPlayCheckScreenshotRequest Request;
	Request.PngPath = PngPathOf(TEXT("refused.png"));

	Request.Source = EPlayCheckScreenshotSource::RenderTarget;
	TestTrue(TEXT("no render target is refused by name"),
		ResultOf(*this, TEXT("a render target request with no target"), Service->Request(Request)).Error.Contains(TEXT("no render target was given")));

	// One byte a pixel: nothing converts it to BGRA.
	const TStrongObjectPtr<UTextureRenderTarget2D> Grey(NewObject<UTextureRenderTarget2D>(GetTransientPackage()));
	Grey->InitCustomFormat(16, 16, PF_G8, /*bInForceLinearGamma=*/true);
	Request.RenderTarget = Grey.Get();
	const FPlayCheckScreenshot NoConversion = ResultOf(*this, TEXT("a request for a format with no conversion"), Service->Request(Request));
	TestTrue(FString::Printf(TEXT("a format with no conversion is refused by name (%s)"), *NoConversion.Error),
		NoConversion.Error.Contains(TEXT("which has no conversion to 8-bit BGRA")));

	// Sized, never made: 4 GB of pixels.
	const TStrongObjectPtr<UTextureRenderTarget2D> Huge(NewObject<UTextureRenderTarget2D>(GetTransientPackage()));
	Huge->RenderTargetFormat = RTF_RGBA8;
	Huge->SizeX = 32768;
	Huge->SizeY = 32768;
	Request.RenderTarget = Huge.Get();
	const FPlayCheckScreenshot TooLarge = ResultOf(*this, TEXT("a request for more pixels than a readback holds"), Service->Request(Request));
	TestTrue(FString::Printf(TEXT("more pixels than a readback holds are refused by name (%s)"), *TooLarge.Error),
		TooLarge.Error.Contains(TEXT("32768x32768 pixels are more than")));
	Request.RenderTarget = nullptr;

	Request.Source = EPlayCheckScreenshotSource::Viewport;
	TestTrue(TEXT("no viewport client is refused by name"),
		ResultOf(*this, TEXT("a viewport request with no client"), Service->Request(Request)).Error.Contains(TEXT("no viewport to read")));

	const TStrongObjectPtr<UGameViewportClient> Bare(NewObject<UGameViewportClient>(GEngine));
	Request.Source = EPlayCheckScreenshotSource::Window;
	Request.ViewportClient = Bare.Get();
	TestTrue(TEXT("a client with no viewport is refused by name"),
		ResultOf(*this, TEXT("a window request for a client with no viewport"), Service->Request(Request)).Error.Contains(TEXT("no viewport to read")));

	FTestViewport Viewport;
	Request.Source = EPlayCheckScreenshotSource::Viewport;
	Request.ViewportClient = Viewport.Client.Get();
	Request.PngPath.Reset();
	TestTrue(TEXT("no PNG path is refused by name"),
		ResultOf(*this, TEXT("a request with no PNG path"), Service->Request(Request)).Error.Contains(TEXT("no PNG path was given")));
	TestEqual(TEXT("a refused request is not kept"), Service->GetPendingCount(), 0);
	Service->Tick();
	FlushRenderingCommands();
	TestEqual(TEXT("a refused request takes no readback slot"), Ring->GetOutstandingCount(), 0);
	TestEqual(TEXT("a refused request copies nothing"), Ring->GetStats().Copies, static_cast<int64>(0));

	Request.PngPath = PngPathOf(TEXT("waiting.png"));
	Request.TimeoutSeconds = 60.0;
	constexpr int32 WaitingRequests = 3;
	TArray<TFuture<FPlayCheckScreenshot>> Waiting;
	for (int32 Index = 0; Index < WaitingRequests; ++Index)
	{
		Waiting.Add(Service->Request(Request));
	}
	// The last one's answer asks again, as a caller's continuation may.
	FString AnswerAtShutdown;
	FString AskedFromThatAnswer;
	Service->Request(Request).Next([&AnswerAtShutdown, &AskedFromThatAnswer, &Request, Asked = Service.Get()](FPlayCheckScreenshot Shot)
	{
		AnswerAtShutdown = Shot.Error;
		AskedFromThatAnswer = Asked->Request(Request).Get().Error;
	});
	TestEqual(TEXT("requests for a viewport that has not drawn wait"), Service->GetPendingCount(), WaitingRequests + 1);

	Service->Shutdown();
	int32 Answered = 0;
	for (const TFuture<FPlayCheckScreenshot>& Future : Waiting)
	{
		Answered += Future.IsReady() && Future.Get().Error.Contains(TEXT("shut down before it was read")) ? 1 : 0;
	}
	TestEqual(TEXT("every request still waiting is answered when the service shuts down"), Answered, WaitingRequests);
	TestTrue(FString::Printf(TEXT("so is the one with a continuation (%s)"), *AnswerAtShutdown), AnswerAtShutdown.Contains(TEXT("shut down before it was read")));
	TestTrue(FString::Printf(TEXT("a request made from a shutdown answer is refused by the service (%s)"), *AskedFromThatAnswer),
		AskedFromThatAnswer.Contains(TEXT("PlayCheck is shutting down")));
	TestTrue(TEXT("a request after the shutdown is refused"),
		ResultOf(*this, TEXT("a request after the shutdown"), Service->Request(Request)).Error.Contains(TEXT("PlayCheck is shutting down")));
	Service.Reset();
	return true;
}

// Another viewport's draw is not the asked viewport's: the request waits, and one with a short timeout ends saying its
// viewport never drew. A viewport that closes ends its request at once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckScreenshotNoDrawTest, "PlayCheck.Screenshot.TimesOutWhenItsViewportNeverDraws", PlayCheckScreenshotTest::Flags)

bool FPlayCheckScreenshotNoDrawTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckScreenshotTest;
	FPlayCheckScreenshots Service;
	FTestViewport Asked;
	FTestViewport Other;
	FPlayCheckScreenshotRequest Request;
	Request.Source = EPlayCheckScreenshotSource::Viewport;
	Request.ViewportClient = Asked.Client.Get();
	Request.PngPath = PngPathOf(TEXT("never_drawn_waiting.png"));
	Request.TimeoutSeconds = 60.0;
	const TFuture<FPlayCheckScreenshot> Waiting = Service.Request(Request);
	Service.HandleViewportRendered(Other.Viewport.Get());
	Service.Tick();
	TestFalse(TEXT("another viewport's draw leaves the request waiting"), Waiting.IsReady());

	Request.PngPath = PngPathOf(TEXT("never_drawn.png"));
	Request.TimeoutSeconds = 0.1;
	const TFuture<FPlayCheckScreenshot> TimedOut = Service.Request(Request);
	Pump(Service, TimedOut, 30.0);
	const FPlayCheckScreenshot Shot = ResultOf(*this, TEXT("a request whose viewport never drew"), TimedOut);
	TestTrue(FString::Printf(TEXT("the timeout says the viewport never drew (%s)"), *Shot.Error),
		Shot.Error.Contains(TEXT("timed out after 0.1 s")) && Shot.Error.Contains(TEXT("its viewport never drew")));
	CheckNamesNoFrame(*this, TEXT("a screenshot that never came"), Shot);
	TestFalse(TEXT("the request with the long timeout still waits"), Waiting.IsReady());

	Asked.Client->Viewport = nullptr;
	Service.Tick();
	TestTrue(TEXT("a viewport that closes ends its request"),
		ResultOf(*this, TEXT("a request whose viewport closed"), Waiting).Error.Contains(TEXT("its viewport closed before it was read")));
	TestEqual(TEXT("nothing is left waiting"), Service.GetPendingCount(), 0);
	return true;
}

// Windows that present nothing hold no readback slot however many wait on them, so another screenshot is still read; one
// with a short timeout ends saying the window did not present and what state the window is in (hidden, for one never
// shown), naming no frame though its draw was stamped.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckScreenshotHiddenWindowTest, "PlayCheck.Screenshot.WindowThatPresentsNothingTimesOutSayingWhy", PlayCheckScreenshotTest::Flags)

bool FPlayCheckScreenshotHiddenWindowTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckScreenshotTest;
	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("skipped: no Slate application, so there is no window to ask"));
		return true;
	}
	constexpr int32 RingDepth = 2;
	constexpr int32 WindowRequests = RingDepth + 1;
	const TSharedRef<FPlayCheckReadbackRing, ESPMode::ThreadSafe> Ring = MakeRing(RingDepth);
	// Never shown, so Slate neither draws nor presents it.
	const TSharedRef<SViewport> Widget = SNew(SViewport);
	const TSharedRef<SWindow> Window = SNew(SWindow)
		.ClientSize(FVector2f(240.0f, 135.0f))
		.FocusWhenFirstShown(false)
		.ActivationPolicy(EWindowActivationPolicy::Never)
		[
			Widget
		];
	FSlateApplication::Get().AddWindow(Window, /*bShowImmediately=*/false);
	{
		FTestViewport Viewport(Widget);
		FPlayCheckScreenshots Service(Ring);
		FPlayCheckScreenshotRequest Request;
		Request.Source = EPlayCheckScreenshotSource::Window;
		Request.ViewportClient = Viewport.Client.Get();
		Request.PngPath = PngPathOf(TEXT("hidden_window_waiting.png"));
		Request.TimeoutSeconds = 60.0;
		TArray<TFuture<FPlayCheckScreenshot>> Waiting;
		for (int32 Index = 0; Index < WindowRequests; ++Index)
		{
			Waiting.Add(Service.Request(Request));
		}
		Service.HandleViewportRendered(Viewport.Viewport.Get());
		Service.Tick();
		TestEqual(TEXT("more requests than the ring has slots wait on the window"), Service.GetPendingCount(), WindowRequests);
		TestEqual(TEXT("requests waiting for a present hold no readback slot"), Ring->GetOutstandingCount(), 0);

		if (HasGpu())
		{
			const FIntPoint Size(16, 16);
			const TStrongObjectPtr<UTextureRenderTarget2D> Target = MakeTarget(Size, RTF_RGBA8, FLinearColor(1.0f, 0.0f, 1.0f, 1.0f));
			const TFuture<FPlayCheckScreenshot> Other = AskTarget(Service, Target.Get(), TEXT("hidden_window_other.png"));
			Pump(Service, Other, 30.0);
			const FPlayCheckScreenshot OtherShot = ResultOf(*this, TEXT("a render target asked while the windows wait"), Other);
			if (TestTrue(FString::Printf(TEXT("another screenshot is read while the windows wait (%s)"), *OtherShot.Error), OtherShot.IsOk()))
			{
				CheckPng(*this, OtherShot.PngPath, Size, FColor(255, 0, 255, 255), /*bToTheCorners=*/true);
			}
		}

		Request.PngPath = PngPathOf(TEXT("hidden_window.png"));
		Request.TimeoutSeconds = 0.1;
		const TFuture<FPlayCheckScreenshot> TimedOut = Service.Request(Request);
		Service.HandleViewportRendered(Viewport.Viewport.Get());
		Pump(Service, TimedOut, 30.0);
		const FPlayCheckScreenshot Shot = ResultOf(*this, TEXT("a request whose window presented nothing"), TimedOut);
		TestTrue(FString::Printf(TEXT("the timeout says the window did not present, and the window's state (%s)"), *Shot.Error),
			Shot.Error.Contains(TEXT("its window did not present the frame asked of it; the window")));
		// The null RHI's windows have no shown state, so there the state is where the window sits.
		TestTrue(FString::Printf(TEXT("a window never shown is called hidden (%s)"), *Shot.Error), !HasGpu() || Shot.Error.Contains(TEXT("the window is hidden")));
		// Its draw was stamped when the present was asked for.
		CheckNamesNoFrame(*this, TEXT("a screenshot whose window presented nothing"), Shot);
		TestTrue(TEXT("its source is still the window"), Shot.Source == EPlayCheckScreenshotSource::Window);
		TestEqual(TEXT("the requests with the long timeout still wait"), Service.GetPendingCount(), WindowRequests);
		TestEqual(TEXT("and still hold no readback slot"), Ring->GetOutstandingCount(), 0);
	}
	TestEqual(TEXT("nothing is outstanding once the service is gone"), Ring->GetOutstandingCount(), 0);
	Window->RequestDestroyWindow();
	return true;
}

// A render target comes back at its own size with its own pixels and the clocks of the world it was asked with, as they
// stood when it was copied; opaque.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckScreenshotRenderTargetTest, "PlayCheck.Screenshot.RenderTargetAtItsOwnSize", PlayCheckScreenshotTest::Flags)

bool FPlayCheckScreenshotRenderTargetTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckScreenshotTest;
	if (!HasGpu())
	{
		AddInfo(TEXT("skipped: no GPU RHI, so nothing is read back"));
		return true;
	}
	const FIntPoint Size(64, 32);
	// Alpha 0, as a scene capture leaves it.
	const TStrongObjectPtr<UTextureRenderTarget2D> Target = MakeTarget(Size, RTF_RGBA8, FLinearColor(1.0f, 0.0f, 1.0f, 0.0f));
	const FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;

	FPlayCheckScreenshots Service;
	FPlayCheckScreenshotRequest Request;
	Request.Source = EPlayCheckScreenshotSource::RenderTarget;
	Request.RenderTarget = Target.Get();
	Request.ClockWorld = &World;
	Request.PngPath = PngPathOf(TEXT("render_target.png"));
	Request.TimeoutSeconds = 30.0;
	// Three world times: as it is asked, as it is copied, and after.
	World.TimeSeconds = 1.0;
	const TFuture<FPlayCheckScreenshot> Future = Service.Request(Request);
	World.TimeSeconds = 2.5;
	Service.Tick();
	APlayerController* Controller = nullptr;
	const FPlayCheckFrameReadings AtCopy = UE::PlayCheck::ReadFrameReadings(&World, Controller);
	World.TimeSeconds = 4.0;
	Pump(Service, Future, 30.0);
	const FPlayCheckScreenshot Shot = ResultOf(*this, TEXT("the render target's screenshot"), Future);
	if (!TestTrue(FString::Printf(TEXT("the render target is read (%s)"), *Shot.Error), Shot.IsOk()))
	{
		return false;
	}
	TestEqual(TEXT("the screenshot is the render target's size"), Shot.Size, Size);
	TestTrue(TEXT("its source is the render target"), Shot.Source == EPlayCheckScreenshotSource::RenderTarget);
	TestTrue(TEXT("it carries the wall clock of its copy"), Shot.WallClockSeconds > 0.0);
	TestEqual(TEXT("its world time is the world's as it was copied, not as it was asked or completed"), Shot.WorldTimeSeconds, 2.5);
	TestEqual(TEXT("its world elapsed time is the world's"), Shot.WorldElapsedTime, AtCopy.WorldElapsedTime);
	TestEqual(TEXT("its world tick counter is the world's"), Shot.WorldTickCounter, AtCopy.WorldTickCounter);
	// The PNG is opaque all the same.
	CheckPng(*this, Shot.PngPath, Size, FColor(255, 0, 255, 255), /*bToTheCorners=*/true);
	return true;
}

// One linear grey comes out the same from an 8-bit, a 10-bit and a half-float target, and equals what an sRGB target
// stores of it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckScreenshotFormatsTest, "PlayCheck.Screenshot.RenderTargetFormatsAgree", PlayCheckScreenshotTest::Flags)

bool FPlayCheckScreenshotFormatsTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckScreenshotTest;
	if (!HasGpu())
	{
		AddInfo(TEXT("skipped: no GPU RHI, so nothing is read back"));
		return true;
	}
	struct FCase
	{
		ETextureRenderTargetFormat Format;
		const TCHAR* Leaf;
	};
	const FCase Cases[] = { { RTF_RGBA8, TEXT("grey_rgba8.png") }, { RTF_RGBA16f, TEXT("grey_rgba16f.png") }, { RTF_RGB10A2, TEXT("grey_rgb10a2.png") },
		{ RTF_RGBA8_SRGB, TEXT("grey_rgba8_srgb.png") } };
	const FIntPoint Size(32, 16);
	// Linear 0.5 is 188 in sRGB.
	const FColor Expected(188, 188, 188, 255);
	FPlayCheckScreenshots Service;
	for (const FCase& Case : Cases)
	{
		const TStrongObjectPtr<UTextureRenderTarget2D> Target = MakeTarget(Size, Case.Format, FLinearColor(0.5f, 0.5f, 0.5f, 1.0f));
		const TFuture<FPlayCheckScreenshot> Future = AskTarget(Service, Target.Get(), Case.Leaf);
		Pump(Service, Future, 30.0);
		const FPlayCheckScreenshot Shot = ResultOf(*this, Case.Leaf, Future);
		if (TestTrue(FString::Printf(TEXT("%s is read (%s)"), Case.Leaf, *Shot.Error), Shot.IsOk()))
		{
			CheckPng(*this, Shot.PngPath, Size, Expected, /*bToTheCorners=*/true);
		}
	}
	return true;
}

// A multisampled target is read from its resolved copy: the multisampled texture itself would assert in the RHI.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckScreenshotMultisampledTest, "PlayCheck.Screenshot.MultisampledRenderTargetIsReadResolved", PlayCheckScreenshotTest::Flags)

bool FPlayCheckScreenshotMultisampledTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckScreenshotTest;
	if (!HasGpu())
	{
		AddInfo(TEXT("skipped: no GPU RHI, so nothing is read back"));
		return true;
	}
	const FIntPoint Size(64, 32);
	const TStrongObjectPtr<UCanvasRenderTarget2D> Target(NewObject<UCanvasRenderTarget2D>(GetTransientPackage()));
	Target->SetSampleCount(ETextureRenderTargetSampleCount::RTSC_4);
	Target->ClearColor = FLinearColor(1.0f, 0.0f, 1.0f, 1.0f);
	Target->InitAutoFormat(Size.X, Size.Y);
	Target->UpdateResourceImmediate(/*bClearRenderTarget=*/true);
	bool bMultisampled = false;
	ENQUEUE_RENDER_COMMAND(PlayCheckScreenshotTestSamples)(
		[Resource = Target->GameThread_GetRenderTargetResource(), &bMultisampled](FRHICommandListImmediate& /*RHICmdList*/)
		{
			const FRHITexture* const Texture = Resource != nullptr ? Resource->GetRenderTargetTexture().GetReference() : nullptr;
			bMultisampled = Texture != nullptr && Texture->IsMultisampled();
		});
	FlushRenderingCommands();
	if (!TestTrue(TEXT("the target's render texture is multisampled"), bMultisampled))
	{
		return false;
	}
	FPlayCheckScreenshots Service;
	const TFuture<FPlayCheckScreenshot> Future = AskTarget(Service, Target.Get(), TEXT("multisampled.png"));
	Pump(Service, Future, 30.0);
	const FPlayCheckScreenshot Shot = ResultOf(*this, TEXT("the multisampled target's screenshot"), Future);
	if (TestTrue(FString::Printf(TEXT("the multisampled target is read (%s)"), *Shot.Error), Shot.IsOk()))
	{
		TestEqual(TEXT("the screenshot is the target's size"), Shot.Size, Size);
		CheckPng(*this, Shot.PngPath, Size, FColor(255, 0, 255, 255), /*bToTheCorners=*/true);
	}
	return true;
}

// A viewport is read behind its own draw: ticks without a draw and another viewport's draw give nothing, and the PNG is the
// colour its draw left, at the viewport's size.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckScreenshotViewportTest, "PlayCheck.Screenshot.ViewportIsReadBehindItsOwnDraw", PlayCheckScreenshotTest::Flags)

bool FPlayCheckScreenshotViewportTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckScreenshotTest;
	if (!HasGpu())
	{
		AddInfo(TEXT("skipped: no GPU RHI, so nothing is read back"));
		return true;
	}
	const FIntPoint Size(96, 54);
	FPlayCheckScreenshots Service;
	FTestViewport Asked(nullptr, Size);
	FTestViewport Other(nullptr, FIntPoint(32, 32));
	FPlayCheckScreenshotRequest Request;
	Request.Source = EPlayCheckScreenshotSource::Viewport;
	Request.ViewportClient = Asked.Client.Get();
	Request.PngPath = PngPathOf(TEXT("viewport.png"));
	Request.TimeoutSeconds = 60.0;
	const TFuture<FPlayCheckScreenshot> Future = Service.Request(Request);
	Other.Draw(Service, FLinearColor(0.0f, 1.0f, 0.0f));
	TestFalse(TEXT("another viewport's draw gives no screenshot"), Pump(Service, Future, 0.1));
	Asked.Draw(Service, FLinearColor(1.0f, 0.0f, 1.0f));
	Pump(Service, Future, 30.0);
	const FPlayCheckScreenshot Shot = ResultOf(*this, TEXT("the viewport's screenshot"), Future);
	if (!TestTrue(FString::Printf(TEXT("the viewport is read (%s)"), *Shot.Error), Shot.IsOk()))
	{
		return false;
	}
	TestEqual(TEXT("the screenshot is the viewport's size"), Shot.Size, Size);
	TestTrue(TEXT("its source is the viewport"), Shot.Source == EPlayCheckScreenshotSource::Viewport);
	CheckPng(*this, Shot.PngPath, Size, FColor(255, 0, 255, 255), /*bToTheCorners=*/true);
	return true;
}

// Every readback slot holding a copy in flight: the request stands over each draw and never waits for a
// slot though a wait would have freed one; once the copies land, its next draw is the one read.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckScreenshotFullRingTest, "PlayCheck.Screenshot.FullRingStandsOverToALaterDraw", PlayCheckScreenshotTest::Flags)

bool FPlayCheckScreenshotFullRingTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckScreenshotTest;
	if (!HasGpu())
	{
		AddInfo(TEXT("skipped: no GPU RHI, so nothing is read back"));
		return true;
	}
	constexpr int32 RingDepth = 2;
	constexpr int32 DrawsWhileFull = 3;
	const FIntPoint Size(96, 54);
	const TSharedRef<FPlayCheckReadbackRing, ESPMode::ThreadSafe> Ring = MakeRing(RingDepth);
	FTestViewport Viewport(nullptr, Size);
	{
		// One draw with nothing asked, so the viewport has its render target.
		FPlayCheckScreenshots Idle(Ring);
		Viewport.Draw(Idle, FLinearColor(1.0f, 0.0f, 0.0f));
		FlushRenderingCommands();
	}
	// The test's own copies fill the ring and stay in flight: nothing polls it until the service ticks. A reservation with no
	// copy would refuse a waiting reserve at once too; a copy in flight is what one would wait for.
	for (int32 Copy = 0; Copy < RingDepth; ++Copy)
	{
		if (!TestTrue(TEXT("the test takes a slot"), Ring->TryReserve() == FPlayCheckReadbackRing::EReserveResult::Reserved))
		{
			return false;
		}
	}
	ENQUEUE_RENDER_COMMAND(PlayCheckScreenshotTestFillRing)(
		[Ring, Target = Viewport.Viewport.Get()](FRHICommandListImmediate& RHICmdList)
		{
			for (int32 Copy = 0; Copy < RingDepth; ++Copy)
			{
				FPlayCheckReadbackTag Tag;
				Tag.Key = TEXT("the test's own");
				Ring->EnqueueCopyWithTransitions_RenderThread(RHICmdList, Target->GetRenderTargetTexture(), FIntRect(0, 0, 8, 8), ERHIAccess::SRVMask,
					MoveTemp(Tag));
			}
		});
	FlushRenderingCommands();
	if (!TestEqual(TEXT("the test's copies are in flight"), Ring->GetStats().Copies, static_cast<int64>(RingDepth)) || !TestTrue(TEXT("the ring is full"), Ring->IsFull()))
	{
		return false;
	}
	{
		FPlayCheckScreenshots Service(Ring);
		FPlayCheckScreenshotRequest Request;
		Request.Source = EPlayCheckScreenshotSource::Viewport;
		Request.ViewportClient = Viewport.Client.Get();
		Request.PngPath = PngPathOf(TEXT("full_ring.png"));
		Request.TimeoutSeconds = 60.0;
		const TFuture<FPlayCheckScreenshot> Future = Service.Request(Request);
		for (int32 Draw = 0; Draw < DrawsWhileFull; ++Draw)
		{
			Viewport.Draw(Service, FLinearColor(1.0f, 0.0f, 0.0f));
		}
		const FPlayCheckReadbackRingStats WhileFull = Ring->GetStats();
		TestEqual(TEXT("each draw was refused a slot"), WhileFull.FullRefusals, static_cast<int64>(DrawsWhileFull));
		TestEqual(TEXT("no draw waited for a slot"), WhileFull.Waits, static_cast<int64>(0));
		TestEqual(TEXT("no draw was given a slot past the ring's depth"), WhileFull.Overflows, static_cast<int64>(0));
		TestEqual(TEXT("the request is still waiting"), Service.GetPendingCount(), 1);
		TestFalse(TEXT("with every slot taken the request stands over its draws"), Future.IsReady());

		// The service's tick lands the test's copies, which frees their slots.
		const double DeadlineSeconds = FPlatformTime::Seconds() + 30.0;
		while (Ring->IsFull() && FPlatformTime::Seconds() < DeadlineSeconds)
		{
			Service.Tick();
			FlushRenderingCommands();
			FPlatformProcess::SleepNoStats(0.001f);
		}
		TestFalse(TEXT("the test's copies landed"), Ring->IsFull());
		Viewport.Draw(Service, FLinearColor(0.0f, 0.0f, 1.0f));
		Pump(Service, Future, 30.0);
		const FPlayCheckScreenshot Shot = ResultOf(*this, TEXT("the screenshot after a slot freed"), Future);
		if (TestTrue(FString::Printf(TEXT("the draw after a slot freed is read (%s)"), *Shot.Error), Shot.IsOk()))
		{
			// Blue is the later draw's: the draws refused a slot were red.
			CheckPng(*this, Shot.PngPath, Size, FColor(0, 0, 255, 255), /*bToTheCorners=*/true);
		}
	}
	TestEqual(TEXT("nothing is outstanding once the service is gone"), Ring->GetOutstandingCount(), 0);
	return true;
}

// A render target standing over a full ring times out saying the ring was full, and one destroyed while it stands over
// ends at once saying so. With no RHI to read back, a render target fails at once rather than waiting.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckScreenshotFullRingTargetTest, "PlayCheck.Screenshot.RenderTargetOverAFullRingSaysWhy", PlayCheckScreenshotTest::Flags)

bool FPlayCheckScreenshotFullRingTargetTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckScreenshotTest;
	const TSharedRef<FPlayCheckReadbackRing, ESPMode::ThreadSafe> Ring = MakeRing(2);
	const TStrongObjectPtr<UTextureRenderTarget2D> Target = MakeTarget(FIntPoint(16, 16), RTF_RGBA8, FLinearColor::Black);
	if (!HasGpu())
	{
		FPlayCheckScreenshots Unread(Ring);
		const TFuture<FPlayCheckScreenshot> Future = AskTarget(Unread, Target.Get(), TEXT("unread_target.png"), 60.0);
		Unread.Tick();
		TestTrue(TEXT("with nothing to read back a render target fails on the first tick, saying so"),
			ResultOf(*this, TEXT("a render target with no RHI"), Future).Error.Contains(TEXT("the null RHI reads nothing back")));
		return true;
	}
	const FPlayCheckReadbackRing::EReserveResult FirstSlot = Ring->TryReserve();
	const FPlayCheckReadbackRing::EReserveResult SecondSlot = Ring->TryReserve();
	if (!TestTrue(TEXT("the test takes both slots"), FirstSlot == FPlayCheckReadbackRing::EReserveResult::Reserved
		&& SecondSlot == FPlayCheckReadbackRing::EReserveResult::Reserved))
	{
		return false;
	}
	{
		FPlayCheckScreenshots Service(Ring);
		const TFuture<FPlayCheckScreenshot> TimedOut = AskTarget(Service, Target.Get(), TEXT("full_ring_target.png"), 0.1);
		Pump(Service, TimedOut, 30.0);
		const FPlayCheckScreenshot Shot = ResultOf(*this, TEXT("a render target that stood over a full ring"), TimedOut);
		TestTrue(FString::Printf(TEXT("the timeout says every readback was in flight (%s)"), *Shot.Error),
			Shot.Error.Contains(TEXT("timed out after 0.1 s: it was tried"))
			&& Shot.Error.Contains(TEXT("be read: all 2 screenshot readbacks were in flight")));
		CheckNamesNoFrame(*this, TEXT("a render target never read"), Shot);

		const TFuture<FPlayCheckScreenshot> Destroyed = AskTarget(Service, Target.Get(), TEXT("destroyed_target.png"), 60.0);
		Service.Tick();
		TestFalse(TEXT("the request stands over the full ring"), Destroyed.IsReady());
		Target->MarkAsGarbage();
		Service.Tick();
		TestTrue(TEXT("a render target destroyed while it stands over ends its request"),
			ResultOf(*this, TEXT("a request whose render target was destroyed"), Destroyed).Error.Contains(TEXT("its render target was destroyed before it was read")));
		TestEqual(TEXT("nothing is left waiting"), Service.GetPendingCount(), 0);
	}
	Ring->CancelReservation();
	Ring->CancelReservation();
	TestEqual(TEXT("nothing is outstanding once the test hands its slots back"), Ring->GetOutstandingCount(), 0);
	return true;
}

// More requests than may hold pixels at once: the first tick copies MaxReading of them however many slots the ring has,
// the rest stand over, and every one is written.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckScreenshotBoundedTest, "PlayCheck.Screenshot.BoundsWhatIsReadAndEncodedAtOnce", PlayCheckScreenshotTest::Flags)

bool FPlayCheckScreenshotBoundedTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckScreenshotTest;
	if (!HasGpu())
	{
		AddInfo(TEXT("skipped: no GPU RHI, so nothing is read back"));
		return true;
	}
	constexpr int32 Requests = FPlayCheckScreenshots::MaxReading + 4;
	const FIntPoint Size(256, 256);
	const TSharedRef<FPlayCheckReadbackRing, ESPMode::ThreadSafe> Ring = MakeRing(16);
	const TStrongObjectPtr<UTextureRenderTarget2D> Target = MakeTarget(Size, RTF_RGBA8, FLinearColor(0.0f, 1.0f, 0.0f, 1.0f));
	FPlayCheckScreenshots Service(Ring);
	TArray<TFuture<FPlayCheckScreenshot>> Futures;
	for (int32 Index = 0; Index < Requests; ++Index)
	{
		Futures.Add(AskTarget(Service, Target.Get(), *FString::Printf(TEXT("bounded_%02d.png"), Index)));
	}
	Service.Tick();
	FlushRenderingCommands();
	TestEqual(TEXT("the first tick copies no more than may hold pixels at once"), Ring->GetStats().Copies, static_cast<int64>(FPlayCheckScreenshots::MaxReading));

	const double DeadlineSeconds = FPlatformTime::Seconds() + 60.0;
	while (Service.GetPendingCount() > 0 && FPlatformTime::Seconds() < DeadlineSeconds)
	{
		Service.Tick();
		FlushRenderingCommands();
		FPlatformProcess::SleepNoStats(0.001f);
	}
	int32 Written = 0;
	for (const TFuture<FPlayCheckScreenshot>& Future : Futures)
	{
		Written += ResultOf(*this, TEXT("one of the bounded screenshots"), Future).IsOk() ? 1 : 0;
	}
	TestEqual(TEXT("every request is written"), Written, Requests);
	TestEqual(TEXT("each request was copied once"), Ring->GetStats().Copies, static_cast<int64>(Requests));
	CheckPng(*this, PngPathOf(TEXT("bounded_11.png")), Size, FColor(0, 255, 0, 255), /*bToTheCorners=*/true);
	return true;
}

// A copy the GPU does not hand back fails its request once the bound passes, naming no frame, and the request after it is
// read once the copy lands.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckScreenshotStuckCopyTest, "PlayCheck.Screenshot.CopyThatNeverLandsIsBounded", PlayCheckScreenshotTest::Flags)

bool FPlayCheckScreenshotStuckCopyTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckScreenshotTest;
	if (!HasGpu() || !GIsThreadedRendering)
	{
		AddInfo(TEXT("skipped: no GPU RHI or no rendering thread to hold a copy back on"));
		return true;
	}
	const FIntPoint Size(16, 16);
	const TStrongObjectPtr<UTextureRenderTarget2D> Target = MakeTarget(Size, RTF_RGBA8, FLinearColor(1.0f, 0.0f, 1.0f, 1.0f));
	FlushRenderingCommands();
	FPlayCheckScreenshots Service;
	Service.SetMaxReadbackSeconds(0.2);

	// The rendering thread stands still, so the copy enqueued behind this never runs: nothing here may wait for that thread
	// until it is let go.
	FEventRef LetGo(EEventMode::ManualReset);
	bool bLetGo = false;
	ENQUEUE_RENDER_COMMAND(PlayCheckScreenshotTestHold)([&LetGo](FRHICommandListImmediate& /*RHICmdList*/) { LetGo->Wait(); });
	ON_SCOPE_EXIT
	{
		if (!bLetGo)
		{
			LetGo->Trigger();
			FlushRenderingCommands();
		}
	};

	const TFuture<FPlayCheckScreenshot> Stuck = AskTarget(Service, Target.Get(), TEXT("stuck_copy.png"), 60.0);
	for (int32 Tick = 0; Tick < 2000 && !Stuck.IsReady(); ++Tick)
	{
		Service.Tick();
		FPlatformProcess::SleepNoStats(0.005f);
	}
	const FPlayCheckScreenshot StuckShot = ResultOf(*this, TEXT("a request whose copy never landed"), Stuck);
	TestTrue(FString::Printf(TEXT("it fails saying its copy did not come back (%s)"), *StuckShot.Error),
		StuckShot.Error.Contains(TEXT("its copy did not come back from the GPU")));
	CheckNamesNoFrame(*this, TEXT("a screenshot whose copy never landed"), StuckShot);
	TestEqual(TEXT("nothing is left waiting"), Service.GetPendingCount(), 0);

	const TFuture<FPlayCheckScreenshot> Next = AskTarget(Service, Target.Get(), TEXT("after_stuck_copy.png"), 60.0);
	Service.Tick();
	bLetGo = true;
	LetGo->Trigger();
	Pump(Service, Next, 30.0);
	const FPlayCheckScreenshot NextShot = ResultOf(*this, TEXT("the request after it"), Next);
	if (TestTrue(FString::Printf(TEXT("the next request is read (%s)"), *NextShot.Error), NextShot.IsOk()))
	{
		CheckPng(*this, NextShot.PngPath, Size, FColor(255, 0, 255, 255), /*bToTheCorners=*/true);
	}
	return true;
}

// Asked in one engine frame, drawn in a later one and completed in one later still: the screenshot names its draw's frame.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckScreenshotFrameTest, "PlayCheck.Screenshot.NamesTheEngineFrameOfItsDraw", PlayCheckScreenshotTest::Flags)

bool FPlayCheckScreenshotFrameTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckScreenshotTest;
	if (!HasGpu())
	{
		AddInfo(TEXT("skipped: no GPU RHI, so nothing is read back"));
		return true;
	}
	const FIntPoint Size(96, 54);
	const TSharedRef<FSpanShot> SpanShot = MakeShared<FSpanShot>();
	SpanShot->Viewport = MakeUnique<FTestViewport>(nullptr, Size);
	SpanShot->Service = MakeUnique<FPlayCheckScreenshots>();
	FPlayCheckScreenshotRequest Request;
	Request.Source = EPlayCheckScreenshotSource::Viewport;
	Request.ViewportClient = SpanShot->Viewport->Client.Get();
	Request.PngPath = PngPathOf(TEXT("frame_of_draw.png"));
	Request.TimeoutSeconds = 60.0;
	SpanShot->Future = SpanShot->Service->Request(Request);
	SpanShot->RequestFrame = GFrameCounter;
	SpanShot->DeadlineSeconds = FPlatformTime::Seconds() + 60.0;

	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, SpanShot, Size]()
	{
		// Each step waits for an engine frame of its own.
		if (SpanShot->DrawFrame == 0)
		{
			if (GFrameCounter > SpanShot->RequestFrame)
			{
				SpanShot->DrawFrame = GFrameCounter;
				// Drawn and not ticked: the request cannot complete in its draw's frame.
				SpanShot->Viewport->Draw(*SpanShot->Service, FLinearColor(1.0f, 0.0f, 1.0f));
			}
			return false;
		}
		if (GFrameCounter == SpanShot->DrawFrame)
		{
			return false;
		}
		SpanShot->Service->Tick();
		if (!SpanShot->Future.IsReady() && FPlatformTime::Seconds() < SpanShot->DeadlineSeconds)
		{
			return false;
		}
		const FPlayCheckScreenshot Shot = ResultOf(*this, TEXT("the screenshot drawn a frame after it was asked for"), SpanShot->Future);
		if (TestTrue(FString::Printf(TEXT("the viewport is read (%s)"), *Shot.Error), Shot.IsOk()))
		{
			TestTrue(FString::Printf(TEXT("it was drawn in a later engine frame (%llu) than it was asked in (%llu), and completed in one later still (%llu)"),
				SpanShot->DrawFrame, SpanShot->RequestFrame, GFrameCounter), SpanShot->DrawFrame > SpanShot->RequestFrame && GFrameCounter > SpanShot->DrawFrame);
			TestEqual(TEXT("it names the engine frame of its draw"), Shot.EngineFrame, static_cast<int64>(SpanShot->DrawFrame));
			CheckPng(*this, Shot.PngPath, Size, FColor(255, 0, 255, 255), /*bToTheCorners=*/true);
		}
		SpanShot->Service.Reset();
		SpanShot->Viewport.Reset();
		return true;
	}));
	return true;
}

// A shown window's viewport comes back as the window presented it: the UI over the viewport is in the PNG, at the
// viewport widget's size on screen.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckScreenshotWindowTest, "PlayCheck.Screenshot.WindowAsItWasPresented", PlayCheckScreenshotTest::Flags)

bool FPlayCheckScreenshotWindowTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckScreenshotTest;
	if (!HasGpu() || !FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("skipped: no GPU RHI or no Slate application, so no window presents"));
		return true;
	}
	const TSharedRef<FWindowShot> WindowShot = MakeShared<FWindowShot>();
	WindowShot->PngPath = PngPathOf(TEXT("window.png"));
	WindowShot->Window = SNew(SWindow)
		.Title(FText::FromString(TEXT("PlayCheck screenshot test")))
		.ClientSize(FVector2f(240.0f, 135.0f))
		.AutoCenter(EAutoCenter::None)
		.ScreenPosition(FVector2f(120.0f, 120.0f))
		.SizingRule(ESizingRule::FixedSize)
		.FocusWhenFirstShown(false)
		.ActivationPolicy(EWindowActivationPolicy::Never)
		.SupportsMaximize(false)
		.SupportsMinimize(false)
		[
			SAssignNew(WindowShot->Widget, SViewport)
		];
	FSlateApplication::Get().AddWindow(WindowShot->Window.ToSharedRef());
	// Slate draws nothing while it sleeps; a timer keeps the window presenting.
	WindowShot->Window->RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateLambda([](double, float) { return EActiveTimerReturnType::Continue; }));
	WindowShot->Viewport = MakeUnique<FTestViewport>(WindowShot->Widget);
	// Added as a game adds its UI: the client put its own layers in the viewport widget when the viewport took it.
	WindowShot->Viewport->Client->AddViewportWidgetContent(SNew(SColorBlock).Color(FLinearColor(0.0f, 1.0f, 0.0f, 1.0f)));
	WindowShot->Service = MakeUnique<FPlayCheckScreenshots>();
	WindowShot->PreTickHandle = FSlateApplication::Get().OnPreTick().AddLambda([WeakShot = TWeakPtr<FWindowShot>(WindowShot)](float)
	{
		const TSharedPtr<FWindowShot> Pinned = WeakShot.Pin();
		if (Pinned.IsValid() && Pinned->Service.IsValid())
		{
			Pinned->Service->HandleViewportRendered(Pinned->Viewport->Viewport.Get());
		}
	});

	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, WindowShot]()
	{
		constexpr int32 FramesBeforeAsking = 5;
		// Asked once the window has painted, so the viewport widget has its place in it.
		if (++WindowShot->FramesShown < FramesBeforeAsking)
		{
			return false;
		}
		if (WindowShot->FramesShown == FramesBeforeAsking)
		{
			FPlayCheckScreenshotRequest Request;
			Request.Source = EPlayCheckScreenshotSource::Window;
			Request.ViewportClient = WindowShot->Viewport->Client.Get();
			Request.PngPath = WindowShot->PngPath;
			Request.TimeoutSeconds = 30.0;
			WindowShot->Future = WindowShot->Service->Request(Request);
			WindowShot->DeadlineSeconds = FPlatformTime::Seconds() + 60.0;
			return false;
		}
		WindowShot->Service->Tick();
		if (!WindowShot->Future.IsReady() && FPlatformTime::Seconds() < WindowShot->DeadlineSeconds)
		{
			return false;
		}
		const FPlayCheckScreenshot Shot = ResultOf(*this, TEXT("the window's screenshot"), WindowShot->Future);
		if (TestTrue(FString::Printf(TEXT("the window's present is read (%s)"), *Shot.Error), Shot.IsOk()))
		{
			const FVector2f WidgetSize = WindowShot->Widget->GetPaintSpaceGeometry().GetAbsoluteSize();
			const FIntPoint Size(FMath::RoundToInt(WidgetSize.X), FMath::RoundToInt(WidgetSize.Y));
			// The reader lets the window's edge take a pixel or two of the widget's rounded region.
			const FIntPoint Clipped = Size - Shot.Size;
			TestTrue(FString::Printf(TEXT("the screenshot is the viewport widget's size on screen (%dx%d of %dx%d)"), Shot.Size.X, Shot.Size.Y, Size.X, Size.Y),
				Clipped.X >= 0 && Clipped.X <= FPlayCheckWindowFrameReader::MaxClippedPixels && Clipped.Y >= 0
				&& Clipped.Y <= FPlayCheckWindowFrameReader::MaxClippedPixels);
			TestTrue(TEXT("its source is the window"), Shot.Source == EPlayCheckScreenshotSource::Window);
			TestTrue(TEXT("it names an engine frame no later than this one"), Shot.EngineFrame > 0 && Shot.EngineFrame <= static_cast<int64>(GFrameCounter));
			CheckPng(*this, Shot.PngPath, Shot.Size, FColor(0, 255, 0, 255), /*bToTheCorners=*/false);
		}
		WindowShot->Destroy();
		return true;
	}));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
