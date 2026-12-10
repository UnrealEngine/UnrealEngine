// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RequiredProgramMainCPPInclude.h"
#include "DynamicRHI.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeExit.h"
#include "RHICommandList.h"
#include "RHIResources.h"
#include "WebRHIStandalone.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#elif PLATFORM_WASM
#include "Wasm/WebRHIBrowserDevice.h"
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
#endif

DEFINE_LOG_CATEGORY_STATIC(LogWebRHIHello, Log, All);

IMPLEMENT_APPLICATION(WebRHIHello, "WebRHIHello");

static const FLinearColor ClearColor(1.0f, 0.0f, 1.0f, 1.0f);

namespace
{
	class FWebRHIErrorCounter final : public FOutputDevice
	{
	public:
		FWebRHIErrorCounter()
		{
			GLog->AddOutputDevice(this);
		}

		virtual ~FWebRHIErrorCounter() override
		{
			GLog->RemoveOutputDevice(this);
		}

		int32 GetNumLogged()
		{
			GLog->Flush();
			return NumErrors;
		}

		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			const bool bIsError = (Verbosity & ELogVerbosity::VerbosityMask) <= ELogVerbosity::Error;
			const bool bIsWebRHI = Category == WebRHICategory;
			NumErrors += bIsError && bIsWebRHI ? 1 : 0;
		}

	private:
		const FName WebRHICategory{ TEXT("LogWebRHI") };
		int32 NumErrors = 0;
	};
}

static int32 ClearFrames(FRHIViewport* Viewport, int32 NumFrames, TFunctionRef<void(int32)> OnFrame)
{
	FWebRHIErrorCounter Errors;
	UE::WebRHI::SetViewportClearColor(Viewport, ClearColor);
	FRHICommandListImmediate& RHICmdList = FRHICommandListImmediate::Get();

	for (int32 Frame = 0; Frame < NumFrames; ++Frame)
	{
		OnFrame(Frame);

		FTextureRHIRef BackBuffer = RHIGetViewportBackBuffer(Viewport);
		RHICmdList.BeginRenderPass(FRHIRenderPassInfo(BackBuffer, ERenderTargetActions::Clear_Store), TEXT("WebRHIHelloClear"));
		RHICmdList.EndRenderPass();
		RHICmdList.EndDrawingViewport(Viewport, FRHIPresentArgs(true, true));
		RHICmdList.EndFrame();
	}

	RHICmdList.SubmitAndBlockUntilGPUIdle();
	UE_LOGF(LogWebRHIHello, Display, "Cleared and presented %d frames on %ls", NumFrames, *GRHIAdapterName);
	return Errors.GetNumLogged();
}

static FColor ClearAndReadBack()
{
	FRHICommandListImmediate& RHICmdList = FRHICommandListImmediate::Get();
	const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(TEXT("WebRHIHelloTarget"), 64, 64, PF_B8G8R8A8)
		.SetFlags(ETextureCreateFlags::RenderTargetable)
		.SetClearValue(FClearValueBinding(ClearColor))
		.SetInitialState(ERHIAccess::RTV);
	FTextureRHIRef Target = RHICmdList.CreateTexture(Desc);
	RHICmdList.BeginRenderPass(FRHIRenderPassInfo(Target, ERenderTargetActions::Clear_Store), TEXT("WebRHIHelloReadBack"));
	RHICmdList.EndRenderPass();
	TArray<FColor> Pixels;
	RHICmdList.ReadSurfaceData(Target, FIntRect(0, 0, 64, 64), Pixels, FReadSurfaceDataFlags());
	return Pixels.Num() == 64 * 64 ? Pixels[32 * 64 + 32] : FColor::Black;
}

static bool UploadAndReadBackBuffer()
{
	FRHICommandListImmediate& RHICmdList = FRHICommandListImmediate::Get();
	constexpr uint32 NumWords = 1000;
	const FRHIBufferCreateDesc Desc = FRHIBufferCreateDesc::Create(TEXT("WebRHIHelloBuffer"), NumWords * sizeof(uint32), sizeof(uint32), EBufferUsageFlags::Static | EBufferUsageFlags::VertexBuffer)
		.SetInitialState(ERHIAccess::VertexOrIndexBuffer);
	FBufferRHIRef Buffer = RHICmdList.CreateBuffer(Desc);
	uint32* Words = static_cast<uint32*>(RHICmdList.LockBuffer(Buffer, 0, NumWords * sizeof(uint32), RLM_WriteOnly));
	for (uint32 Index = 0; Index < NumWords; ++Index)
	{
		Words[Index] = Index * 2654435761u;
	}
	RHICmdList.UnlockBuffer(Buffer);
	const uint32* Read = static_cast<const uint32*>(RHICmdList.LockBuffer(Buffer, 4, (NumWords - 2) * sizeof(uint32), RLM_ReadOnly));
	bool bMatch = true;
	for (uint32 Index = 0; Index < NumWords - 2; ++Index)
	{
		bMatch &= Read[Index] == (Index + 1) * 2654435761u;
	}
	RHICmdList.UnlockBuffer(Buffer);
	return bMatch;
}

#if PLATFORM_WINDOWS

static constexpr int32 NumFrames = 120;


static LRESULT CALLBACK HelloWindowProc(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam)
{
	if (Message == WM_CLOSE)
	{
		return 0;
	}

	return DefWindowProcW(Window, Message, WParam, LParam);
}

static HWND CreateHelloWindow()
{
	WNDCLASSEXW WindowClass = {};
	WindowClass.cbSize = sizeof(WindowClass);
	WindowClass.lpfnWndProc = &HelloWindowProc;
	WindowClass.hInstance = GetModuleHandleW(nullptr);
	WindowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
	WindowClass.lpszClassName = TEXT("WebRHIHello");
	RegisterClassExW(&WindowClass);

	const DWORD FixedSizeStyle = WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
	return CreateWindowExW(WS_EX_TOPMOST, TEXT("WebRHIHello"), TEXT("WebRHIHello"), FixedSizeStyle | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT, 800, 450, nullptr, nullptr, WindowClass.hInstance, nullptr);
}

static void PumpMessages()
{
	MSG Message;
	while (PeekMessageW(&Message, nullptr, 0, 0, PM_REMOVE))
	{
		TranslateMessage(&Message);
		DispatchMessageW(&Message);
	}
}

// What the desktop shows at the window's client centre, as the compositor presents it.
static FColor ReadScreenPixel(HWND Window, const RECT& ClientRect)
{
	POINT Centre = { (ClientRect.right - ClientRect.left) / 2, (ClientRect.bottom - ClientRect.top) / 2 };
	ClientToScreen(Window, &Centre);
	HDC ScreenDC = GetDC(nullptr);
	const COLORREF Pixel = GetPixel(ScreenDC, Centre.x, Centre.y);
	ReleaseDC(nullptr, ScreenDC);
	return FColor(GetRValue(Pixel), GetGValue(Pixel), GetBValue(Pixel), 255);
}

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	FTaskTagScope Scope(ETaskTag::EGameThread);
	ON_SCOPE_EXIT
	{
		RequestEngineExit(TEXT("Exiting"));
		FEngineLoop::AppPreExit();
		FModuleManager::Get().UnloadModulesAtShutdown();
		FEngineLoop::AppExit();
	};

	if (int32 Ret = GEngineLoop.PreInit(ArgC, ArgV))
	{
		return Ret;
	}

	HWND Window = CreateHelloWindow();
	if (!Window)
	{
		UE_LOGF(LogWebRHIHello, Error, "WEBRHIHELLO FAIL: window creation (error %u)", uint32(GetLastError()));
		return 1;
	}

	SetForegroundWindow(Window);
	RECT ClientRect;
	GetClientRect(Window, &ClientRect);

	FColor Pixel;
	FColor ReadBack;
	bool bBuffer = false;
	int32 NumClearErrors = 0;
	UE::WebRHI::CreateStandaloneRHI();
	{
		const FIntPoint WindowSize(ClientRect.right - ClientRect.left, ClientRect.bottom - ClientRect.top);
		const bool bFullScreen = false;
		FViewportRHIRef Viewport = RHICreateViewport(FRHIViewportCreateDesc(Window, WindowSize, PF_B8G8R8A8, bFullScreen, FRHIViewportHDRDesc()));
		NumClearErrors = ClearFrames(Viewport, NumFrames, [Window, &ClientRect, &Pixel](int32 Frame)
		{
			PumpMessages();
			if (Frame == NumFrames - 1)
			{
				Pixel = ReadScreenPixel(Window, ClientRect);
			}
		});
		ReadBack = ClearAndReadBack();
		bBuffer = UploadAndReadBackBuffer();
	}
	UE::WebRHI::DestroyStandaloneRHI();
	DestroyWindow(Window);

	// A locked or covered desktop shows something else on screen, so the readback decides
	const FColor Expected = ClearColor.ToFColor(false);
	const bool bOnScreen = Pixel.R == Expected.R && Pixel.G == Expected.G && Pixel.B == Expected.B;
	const bool bCleared = ReadBack == Expected;
	const bool bIsPass = bCleared && bBuffer && NumClearErrors == 0;
	UE_LOGF(LogWebRHIHello, Display, "WEBRHIHELLO %ls: render target readback (%d,%d,%d,%d), buffer upload readback %ls, %d WebRHI errors while clearing and presenting, client centre on screen (%d,%d,%d)%ls, clear colour (%d,%d,%d)", bIsPass ? TEXT("PASS") : TEXT("FAIL"),
		ReadBack.R, ReadBack.G, ReadBack.B, ReadBack.A, bBuffer ? TEXT("matches") : TEXT("differs"), NumClearErrors, Pixel.R, Pixel.G, Pixel.B, bOnScreen ? TEXT("") : TEXT(" (not the clear colour)"), Expected.R, Expected.G, Expected.B);
	return bIsPass ? 0 : 1;
}

#elif PLATFORM_WASM

static FString GCommandLine;

// Runs once the browser has resolved the device. The canvas keeps the last clear, so the RHI stays up.
static void OnBrowserDeviceReady()
{
	FTaskTagScope::SetTagNone();
	FTaskTagScope Scope(ETaskTag::EGameThread);
	if (GEngineLoop.PreInit(*GCommandLine) != 0)
	{
		UE_LOGF(LogWebRHIHello, Error, "WEBRHIHELLO FAIL: PreInit");
		return;
	}

	int Width = 0;
	int Height = 0;
	const EMSCRIPTEN_RESULT SizeResult = emscripten_get_canvas_element_size("#canvas", &Width, &Height);
	if (SizeResult != EMSCRIPTEN_RESULT_SUCCESS || Width <= 0 || Height <= 0)
	{
		UE_LOGF(LogWebRHIHello, Error, "WEBRHIHELLO FAIL: canvas size %dx%d (result %d)", Width, Height, int32(SizeResult));
		return;
	}

	UE::WebRHI::CreateStandaloneRHI();
	static FViewportRHIRef Viewport = RHICreateViewport(nullptr, uint32(Width), uint32(Height), false, PF_B8G8R8A8);
	const int32 NumClearErrors = ClearFrames(Viewport, 1, [](int32) {});
	const FColor ReadBack = ClearAndReadBack();
	const FColor Expected = ClearColor.ToFColor(false);
	const bool bCleared = ReadBack == Expected;
	const bool bBuffer = UploadAndReadBackBuffer();
	const bool bIsPass = bCleared && bBuffer && NumClearErrors == 0;
	UE_LOGF(LogWebRHIHello, Display, "WEBRHIHELLO %ls: render target readback (%d,%d,%d,%d), buffer upload readback %ls, %d WebRHI errors while clearing and presenting; the %dx%d canvas is not read back",
		bIsPass ? TEXT("PASS") : TEXT("FAIL"), ReadBack.R, ReadBack.G, ReadBack.B, ReadBack.A, bBuffer ? TEXT("matches") : TEXT("differs"), NumClearErrors, Width, Height);
}

int main(int ArgC, char* ArgV[])
{
	GCommandLine = FCommandLine::BuildFromArgV(nullptr, ArgC, ArgV, nullptr);
	UE::WebRHI::BeginCreateBrowserDevice(&OnBrowserDeviceReady);
	emscripten_exit_with_live_runtime();
}

#endif
