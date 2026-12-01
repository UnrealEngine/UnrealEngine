// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	D3D12Viewport.cpp: D3D viewport RHI implementation.
=============================================================================*/

#include "WindowsD3D12Viewport.h"
#include "D3D12RHIPrivate.h"
#include "Features/IModularFeatures.h"
#include "RenderingThread.h"
#include "RHIUtilities.h"
#include "HAL/ThreadHeartBeat.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "RHIFramePacing.h"
#include "Windows/IDXGISwapchainProvider.h"

#include "Windows/AllowWindowsPlatformTypes.h"

/**
 * Creates a FD3D12Surface to represent a swap chain's back buffer.
 */
static FD3D12Texture* GetSwapChainSurface(FD3D12Device* Parent, EPixelFormat PixelFormat, uint32 SizeX, uint32 SizeY, IDXGISwapChain* SwapChain, uint32 BackBufferIndex)
{
	// Grab the back buffer
	TRefCountPtr<ID3D12Resource> BackBufferResource;
	if (SwapChain)
	{
		VERIFYD3D12RESULT_EX(SwapChain->GetBuffer(BackBufferIndex, IID_PPV_ARGS(BackBufferResource.GetInitReference())), Parent->GetDevice());
	}
	else
	{
		const D3D12_HEAP_PROPERTIES HeapProps = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT, (uint32)Parent->GetGPUIndex(), Parent->GetGPUMask().GetNative());

		// Create custom back buffer texture as no swap chain is created in pixel streaming windowless mode
		D3D12_RESOURCE_DESC TextureDesc;
		TextureDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		TextureDesc.Alignment = 0;
		TextureDesc.Width  = SizeX;
		TextureDesc.Height = SizeY;
		TextureDesc.DepthOrArraySize = 1;
		TextureDesc.MipLevels = 1;
		TextureDesc.Format = UE::DXGIUtilities::GetSwapChainFormat(PixelFormat);
		TextureDesc.SampleDesc.Count = 1;
		TextureDesc.SampleDesc.Quality = 0;
		TextureDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
		TextureDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

		Parent->GetParentAdapter()->CreateCommittedResourceRaw(
			HeapProps,
			D3D12_HEAP_FLAG_NONE,
			TextureDesc,
			ED3D12Access::Present,
			nullptr,
			BackBufferResource);
	}

	return CreateBackBufferTexture(Parent, PixelFormat, BackBufferIndex, BackBufferResource);
}

static int32 GD3D12UseAllowTearing = 1;
static FAutoConsoleVariableRef CVarD3DUseAllowTearing(
	TEXT("r.D3D12.UseAllowTearing"),
	GD3D12UseAllowTearing,
	TEXT("Enable new dxgi flip mode with d3d12"),
	ECVF_RenderThreadSafe | ECVF_ReadOnly
);

#if UE_TASK_TIMING_ENABLE

bool FD3D12DynamicRHI::ShouldTrackFlips()
{
	// Needs the flip thread.
	if (!FPlatformProcess::SupportsMultithreading())
	{
		return false;
	}

	if (GIsEditor)
	{
		// Only run in the client for now...
		return false;
	}

	// nDisplay presents the swap chain itself and sets its frame latency, which would desynchronize the flip accounting.
	if (FParse::Param(FCommandLine::Get(), TEXT("dc_cluster")) || FModuleManager::Get().IsModuleLoaded(TEXT("DisplayCluster")))
	{
		return false;
	}

	return true;
}

// Waits on a swap chain's frame-latency waitable object. DXGI releases it each time a present retires from the swap chain's
// present queue, i.e. is flipped to the display, so each wake is taken as the flip of the oldest present still waiting for one.
class FD3D12ViewportFlipThread final : private FRunnable
{
public:
	FD3D12ViewportFlipThread(HANDLE InWaitable, TSharedRef<FD3D12ViewportFlipState> InState)
		: Waitable(InWaitable)
		, StopEvent(CreateEvent(nullptr, true, false, nullptr))
		, FlipCount(InState->NextFlipCount)
		, State(MoveTemp(InState))
		, Thread(FRunnableThread::Create(this, TEXT("D3D12ViewportFlipThread"), 0, TPri_Highest))
	{}

	void Shutdown(uint64 LastFlipCount)
	{
		StopCount = LastFlipCount;
		delete this;
	}

private:
	virtual ~FD3D12ViewportFlipThread()
	{
		SetEvent(StopEvent);

		if (Thread)
		{
			Thread->WaitForCompletion();
			delete Thread;
		}

		CloseHandle(StopEvent);
	}

	virtual uint32 Run() override
	{
		HANDLE const Handles[] =
		{
			Waitable,
			StopEvent
		};

		if (!State->bFirstFlipConsumed)
		{
			// Consume the first event.
			verify(WaitForSingleObject(Waitable, 0) == WAIT_OBJECT_0);
			State->bFirstFlipConsumed = true;
		}

		while (WaitForMultipleObjects(UE_ARRAY_COUNT(Handles), Handles, FALSE, INFINITE) == WAIT_OBJECT_0)
		{
			FD3D12DynamicRHI::GetD3DRHI()->FlipComplete(
			{
				FPlatformTime::Cycles64(),
				FlipCount++,
				State
			});
		}

		// Drain any remaining flips before exiting
		while (FlipCount < StopCount)
		{
			verify(WaitForSingleObject(Waitable, INFINITE) == WAIT_OBJECT_0);
			
			FD3D12DynamicRHI::GetD3DRHI()->FlipComplete(
			{
				FPlatformTime::Cycles64(),
				FlipCount++,
				State
			});
		}

		return 0;
	}

	HANDLE const Waitable;
	HANDLE const StopEvent;

	uint64 FlipCount = 0;
	std::atomic<uint64> StopCount {};

	TSharedRef<FD3D12ViewportFlipState> const State;

	FRunnableThread* Thread = nullptr;
};

#else

static int32 GD3D12MaximumFrameLatency = 0;
static FAutoConsoleVariableRef CVarD3D12MaximumFrameLatency(
	TEXT("r.D3D12.MaximumFrameLatency"),
	GD3D12MaximumFrameLatency,
	TEXT("Maximum number of frames that can be queued to the swap chain, enforced by creating the swap chain with a frame-latency waitable object and waiting on it before each present.\n")
	TEXT("<= 0: DXGI default queue depth and present blocking behavior (default 0)\n")
	TEXT("1-16: queue depth applied at swap chain creation; values above 16 are clamped (DXGI limit).\n")
	TEXT("Not applied when the swap chain is created by an external provider."),
	ECVF_ReadOnly
);

#endif

FWindowsD3D12Viewport::FWindowsD3D12Viewport(class FD3D12Adapter* InParent, const FRHIViewportCreateDesc& CreateDesc, uint32 InNumBackBuffers)
	: FD3D12Viewport(InParent, CreateDesc)
	, bTargetFullscreen(CreateDesc.bFullScreen)
	, bNeedSwapChain(!FParse::Param(FCommandLine::Get(), TEXT("RenderOffScreen")))
	, NumBackBuffers(InNumBackBuffers)
{
	check(NumBackBuffers > 0);
	BackBuffers.SetNum(NumBackBuffers);
	check(IsInGameThread());
	GetParentAdapter()->GetViewports().Add(this);

	FD3D12Adapter* Adapter = GetParentAdapter();

	// Make sure we flush any pending GPU work that uses existing swapchains before we start using a potentially recycled HWND.
	FlushRenderingCommands();
	Adapter->BlockUntilIdle();

	IDXGIFactory2* Factory2 = Adapter->GetDXGIFactory2();

	TArray<IDXGISwapchainProvider*> DXGISwapchainProviderModules = IModularFeatures::Get().GetModularFeatureImplementations<IDXGISwapchainProvider>(IDXGISwapchainProvider::GetModularFeatureName());
	IDXGISwapchainProvider* DXGISwapchainProvider = nullptr;
	for (IDXGISwapchainProvider* ProviderModule : DXGISwapchainProviderModules)
	{
		if (ProviderModule->SupportsRHI(ERHIInterfaceType::D3D12))
		{
			DXGISwapchainProvider = ProviderModule;
			break;
		}
	}

	if (DXGISwapchainProvider)
	{
		static bool bCustomSwapchainLogged = false;
		if (!bCustomSwapchainLogged)
		{
			UE_LOGF(LogD3D12RHI, Log, "Found a custom swapchain provider: '%ls'.", DXGISwapchainProvider->GetProviderName());
			bCustomSwapchainLogged = true;
		}
	}

	bAllowTearing = false;
	if (GD3D12UseAllowTearing)
	{
		if (IDXGIFactory5* Factory5 = Adapter->GetDXGIFactory5())
		{
			BOOL AllowTearing = FALSE;
			Factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &AllowTearing, sizeof(AllowTearing));
			bAllowTearing = (AllowTearing != FALSE);
		}
	}

	bool bStereoMode = false;
	if (FD3D12DynamicRHI::GetD3DRHI()->IsQuadBufferStereoEnabled())
	{
		if (Factory2->IsWindowedStereoEnabled())
		{
			bStereoMode = true;
		}
		else
		{
			UE_LOGF(LogD3D12RHI, Log, "FD3D12Viewport::FD3D12Viewport was not able to create stereo SwapChain; Please enable stereo in driver settings.");
			FD3D12DynamicRHI::GetD3DRHI()->DisableQuadBufferStereo();
		}
	}

	InitializeBackBufferArrays();

#if UE_TASK_TIMING_ENABLE
	// Latency 1, so each wake of the flip thread is the newest flip; with N, the first N waits return at once. ThrottlePresentQueue sets the actual queue depth.
	const int32 MaximumFrameLatency = 1;
#else
	// DXGI rejects maximum frame latencies above 16 with E_INVALIDARG
	const int32 MaximumFrameLatency = FMath::Clamp(GD3D12MaximumFrameLatency, 0, 16);
#endif

	// Create the swapchain.
	if (bNeedSwapChain)
	{
		// The command queue used here is irrelevant in regard to multi - GPU as it gets overridden in the Resize
		ID3D12CommandQueue* CommandQueue = Adapter->GetDevice(0)->GetQueue(ED3D12QueueType::Direct).D3DCommandQueue;

		UINT SwapChainFlags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
		if (bAllowTearing)
		{
			SwapChainFlags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
		}

		// Any previously acquired handle belongs to a chain this creation replaces
		if (FrameLatencyWaitableObject)
		{
			CloseHandle(FrameLatencyWaitableObject);
			FrameLatencyWaitableObject = nullptr;
		}

	#if UE_TASK_TIMING_ENABLE

		bFrameLatencyWaitableObject = false;

		if (DXGISwapchainProvider == nullptr && FD3D12DynamicRHI::ShouldTrackFlips())
		{
			FlipState = FD3D12ViewportFlipState::Create();
			if (FlipState)
			{
				SwapChainFlags |= DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
				bFrameLatencyWaitableObject = true;
			}
		}

	#else

		// An external provider owns its swap chain's creation flags and latency management; a chain
		// carrying the waitable flag that nobody waits on has NO latency limit at all, so the
		// waitable path is only taken when this code both creates the chain and services the wait
		bFrameLatencyWaitableObject = MaximumFrameLatency > 0 && DXGISwapchainProvider == nullptr;
		if (bFrameLatencyWaitableObject)
		{
			SwapChainFlags |= DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
		}
		else if (MaximumFrameLatency > 0)
		{
			UE_LOGF(LogD3D12RHI, Warning, "r.D3D12.MaximumFrameLatency not applied: swap chain is created by an external provider");
		}

	#endif

		DXGI_SWAP_CHAIN_DESC1 SwapChainDesc1{};

		SwapChainDesc1.Width       = CreateDesc.Size.X;
		SwapChainDesc1.Height      = CreateDesc.Size.Y;
		SwapChainDesc1.Format      = UE::DXGIUtilities::GetSwapChainFormat(CreateDesc.PixelFormat);
		SwapChainDesc1.Stereo      = bStereoMode ? TRUE : FALSE;
		SwapChainDesc1.SampleDesc.Count = 1;
		SwapChainDesc1.SampleDesc.Quality = 0;
		SwapChainDesc1.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT | DXGI_USAGE_SHADER_INPUT;
		SwapChainDesc1.BufferCount = NumBackBuffers;
		SwapChainDesc1.Scaling     = DXGI_SCALING_NONE;
		SwapChainDesc1.SwapEffect  = DXGI_SWAP_EFFECT_FLIP_DISCARD;
		SwapChainDesc1.AlphaMode   = DXGI_ALPHA_MODE_UNSPECIFIED;
		SwapChainDesc1.Flags       = SwapChainFlags;

		DXGI_SWAP_CHAIN_FULLSCREEN_DESC FullscreenDesc{};
		FullscreenDesc.RefreshRate.Numerator   = 0;
		FullscreenDesc.RefreshRate.Denominator = 0;
		FullscreenDesc.ScanlineOrdering        = DXGI_MODE_SCANLINE_ORDER_UNSPECIFIED;
		FullscreenDesc.Scaling                 = DXGI_MODE_SCALING_UNSPECIFIED;
		FullscreenDesc.Windowed                = !CreateDesc.bFullScreen;

		HRESULT hr = DXGISwapchainProvider ?
			DXGISwapchainProvider->CreateSwapChainForHwnd(Factory2, CommandQueue, WindowHandle, &SwapChainDesc1, &FullscreenDesc, nullptr, SwapChain1.GetInitReference()) :
			Factory2->CreateSwapChainForHwnd(CommandQueue, WindowHandle, &SwapChainDesc1, &FullscreenDesc, nullptr, SwapChain1.GetInitReference());

		if (FAILED(hr))
		{
			UE_LOGF(LogD3D12RHI, Warning, "Failed to create swapchain with the following parameters:");
			UE_LOGF(LogD3D12RHI, Warning, "\tWidth: %d Height: %d DXGI format: %d", SwapChainDesc1.Width, SwapChainDesc1.Height, SwapChainDesc1.Format);
			UE_LOGF(LogD3D12RHI, Warning, "\tBack buffer count: %d", SwapChainDesc1.BufferCount);
			UE_LOGF(LogD3D12RHI, Warning, "\tWindows handle: 0x%llx (IsWindow: %ls)", WindowHandle, IsWindow(WindowHandle) ? TEXT("true") : TEXT("false"));
			UE_LOGF(LogD3D12RHI, Warning, "\tFullscreen: %ls", CreateDesc.bFullScreen ? TEXT("true") : TEXT("false"));
			UE_LOGF(LogD3D12RHI, Warning, "\tSwapchain flags: 0x%08x", SwapChainDesc1.Flags);
			UE_LOGF(LogD3D12RHI, Warning, "\tCustom swapchain provider: %ls", DXGISwapchainProvider ? DXGISwapchainProvider->GetProviderName() : TEXT("none"));

			// DXGI does not support CreateSwapChainForHwnd on WS_EX_LAYERED windows; DWM owns the composition path for layered windows.
			// The call usually succeeds quietly on most driver/OS combos but DWM can reject it with E_ACCESSDENIED under stress (e.g. during a recursive FlushRenderingCommands triggered by another subsystem's teardown).
			// In that case gracefully degrade rather than fatal: leave SwapChain1 null and clear bNeedSwapChain so the rest of Init (and subsequent Resize / Present) falls through the existing null-swapchain code paths used by pixel streaming windowless mode (GetSwapChainSurface creates CPU-side back buffers when SwapChain is null, Present is guarded by if (SwapChain1)).
			const bool bIsLayeredWindow = IsWindow(WindowHandle) &&
				(GetWindowLongPtr(WindowHandle, GWL_EXSTYLE) & WS_EX_LAYERED) != 0;
			if (hr == E_ACCESSDENIED && bIsLayeredWindow)
			{
				UE_LOGF(LogD3D12RHI, Warning, "Window 0x%llx has WS_EX_LAYERED. DXGI does not support swapchains on layered windows; continuing without a swapchain for this viewport.", WindowHandle);
				bNeedSwapChain = false;
			}
			else
			{
				VERIFYD3D12RESULT(hr);
			}
		}

		if (SwapChain1)
		{
			SwapChain1->QueryInterface(IID_PPV_ARGS(SwapChain2.GetInitReference()));
			SwapChain1->QueryInterface(IID_PPV_ARGS(SwapChain3.GetInitReference()));
			SwapChain1->QueryInterface(IID_PPV_ARGS(SwapChain4.GetInitReference()));

		#if UE_INPUT_LATENCY_TRACKING
			FRHIFrameFlipStatTrackingRunnable::Create(SwapChain1);
		#endif
		}
	}

	{
		// Don't make the windows association call and release back buffer at the same time (see notes on critical section)
		FScopeLock Lock(&DXGIBackBufferLock);

		// Set the DXGI message hook to not change the window behind our back.
		Factory2->MakeWindowAssociation(WindowHandle, DXGI_MWA_NO_WINDOW_CHANGES);
	}

	// Configure to setup mGPU correctly.
	Configure(CreateDesc);

	if (bFrameLatencyWaitableObject)
	{
		if (SwapChain2)
		{
			VERIFYD3D12RESULT(SwapChain2->SetMaximumFrameLatency(MaximumFrameLatency));
			FrameLatencyWaitableObject = SwapChain2->GetFrameLatencyWaitableObject();
			UE_LOGF(LogD3D12RHI, Log, "Swap chain created with frame-latency waitable object, maximum frame latency %d", MaximumFrameLatency);

		#if UE_TASK_TIMING_ENABLE
			StartFlipTracking();
		#endif
		}
		else
		{
			// The flag is latched on the chain and cannot be removed by ResizeBuffers; with
			// no handle to wait on, the present queue is unbounded until recreation
			UE_LOGF(LogD3D12RHI, Error, "IDXGISwapChain2 unavailable on a swap chain created with the frame-latency waitable flag; present queue is unbounded");
		}
	}

	// Tell the window to redraw when they can.
	// @todo: For Slate viewports, it doesn't make sense to post WM_PAINT messages (we swallow those.)
	::PostMessageW(WindowHandle, WM_PAINT, 0, 0);
}

FWindowsD3D12Viewport::~FWindowsD3D12Viewport()
{
	check(IsInRHIThread() || IsInRenderingThread());

#if UE_TASK_TIMING_ENABLE
	StopFlipTracking();
#endif

	// If the swap chain was in fullscreen mode, switch back to windowed before releasing the swap chain.
	// DXGI throws an error otherwise.
	if (SwapChain1)
	{
		SwapChain1->SetFullscreenState(0, nullptr);
	}

	GetParentAdapter()->GetViewports().Remove(this);

#if UE_INPUT_LATENCY_TRACKING
	if (SwapChain1.IsValid())
	{
		FRHIFrameFlipStatTrackingRunnable::Release();
	}
#endif

	if (FrameLatencyWaitableObject)
	{
		CloseHandle(FrameLatencyWaitableObject);
		FrameLatencyWaitableObject = nullptr;
	}
}

void FWindowsD3D12Viewport::ConditionalResetSwapChain(bool bIgnoreFocus)
{
	if (!bIsValid && SwapChain1)
	{
		if (bFullscreenLost)
		{
			FlushRenderingCommands();
			bFullscreenLost = false;

			FRHIViewportDesc WindowedDesc = GetDesc();
			WindowedDesc.bFullScreen = false;
			WindowedDesc.HDR = TargetHDR;
			Configure(WindowedDesc);
		}
		else
		{
			// Check if the viewport's window is focused before resetting the swap chain's fullscreen state.
			HWND FocusWindow = ::GetFocus();
			const bool bIsFocused = FocusWindow == WindowHandle;
			const bool bIsIconic = !!::IsIconic(WindowHandle);
			if (bIgnoreFocus || (bIsFocused && !bIsIconic))
			{
				FlushRenderingCommands();

			#if UE_TASK_TIMING_ENABLE
				bool bWasTrackingFlips = StopFlipTracking();
				ON_SCOPE_EXIT
				{
					if (bWasTrackingFlips)
					{
						StartFlipTracking();
					}
				};
			#endif

				HRESULT Result = SwapChain1->SetFullscreenState(bTargetFullscreen, nullptr);
				if (SUCCEEDED(Result))
				{
					bIsValid = true;
				}
				else if (Result != DXGI_ERROR_NOT_CURRENTLY_AVAILABLE && Result != DXGI_STATUS_MODE_CHANGE_IN_PROGRESS)
				{
					const TCHAR* Name = nullptr;
					switch (Result)
					{
#define CASE_ERROR_NAME(x)	case x: Name = TEXT(#x); break
						EMBED_DXGI_ERROR_LIST(CASE_ERROR_NAME, ;)
#undef CASE_ERROR_NAME
					default:
						Name = TEXT("unknown error status");
						break;
					}
					UE_LOGF(LogD3D12RHI, Error, "IDXGISwapChain::SetFullscreenState returned 0x%08x, %ls.", Result, Name);

					if (bTargetFullscreen)
					{
						// Something went wrong, attempt to proceed in windowed mode.
						Result = SwapChain1->SetFullscreenState(FALSE, nullptr);
						if (SUCCEEDED(Result))
						{
							bIsValid = true;
							bTargetFullscreen = false;
						}
					}
				}

				// Configure stores the desc itself once it has finished. Otherwise this is a deferred change being applied
				// from RHITick, so record the swap chain's new fullscreen state.
				if (bIsValid && !bResizeInProgress)
				{
					UpdateViewportDesc(GetAppliedDesc(GetDesc().Size, GetDesc().PixelFormat));
				}
			}
		}
	}
}

/**
* Create the dummy back buffer textures - They don't have actual D3D resource but are used to always reference the current back buffer index on the RHI thread
*/
FD3D12Texture* FWindowsD3D12Viewport::CreateDummyBackBufferTextures(FD3D12Adapter* InAdapter, EPixelFormat InPixelFormat, uint32 InSizeX, uint32 InSizeY)
{
	// active stereoscopy uses RHI resources with 2DArray type
	bool const bQuadBufferStereo = FD3D12DynamicRHI::GetD3DRHI()->IsQuadBufferStereoEnabled();
	FRHITextureCreateDesc CreateDesc =
		FRHITextureCreateDesc::Create(TEXT("BackBufferReference"),
			bQuadBufferStereo ? ETextureDimension::Texture2DArray : ETextureDimension::Texture2D)
		.SetArraySize(bQuadBufferStereo ? 2 : 1)
		.SetExtent(FIntPoint(InSizeX, InSizeY))
		.SetFormat(InPixelFormat)
		.SetFlags(ETextureCreateFlags::RenderTargetable | ETextureCreateFlags::Presentable | ETextureCreateFlags::ResolveTargetable)
		.SetInitialState(ERHIAccess::Present);

	FD3D12Texture* Result = InAdapter->CreateLinkedObject<FD3D12Texture>(FRHIGPUMask::All(), [this, &CreateDesc](FD3D12Device* Device, FD3D12Texture* FirstLinkedObject)
		{
			return new FD3D12BackBufferReferenceTexture2D(CreateDesc, this, Device);
		});
	return Result;
}

inline DXGI_MODE_DESC SetupDXGI_MODE_DESC(uint32 SizeX, uint32 SizeY, EPixelFormat PixelFormat)
{
	DXGI_MODE_DESC Ret{};
	Ret.Width = SizeX;
	Ret.Height = SizeY;
	Ret.Format = UE::DXGIUtilities::GetSwapChainFormat(PixelFormat);
	return Ret;
}

void FWindowsD3D12Viewport::InitializeBackBufferArrays()
{
#if WITH_MGPU
	// This is a temporary helper to visualize what each GPU is rendering. 
	// Not specifying a value will cycle swap chain through all GPUs.
	BackbufferMultiGPUBinding = 0;
	if (GNumExplicitGPUsForRendering > 1)
	{
		if (FParse::Value(FCommandLine::Get(), TEXT("PresentGPU="), BackbufferMultiGPUBinding))
		{
			BackbufferMultiGPUBinding = FMath::Clamp<int32>(BackbufferMultiGPUBinding, INDEX_NONE, (int32)GNumExplicitGPUsForRendering - 1) ;
		}
	}
#endif // WITH_MGPU

	for (FBackBufferData& Data : BackBuffers)
	{
		Data = FBackBufferData();
	}
}

FRHIViewportDesc FWindowsD3D12Viewport::GetAppliedDesc(FIntPoint Size, EPixelFormat PixelFormat) const
{
	// Without a swap chain (-RenderOffScreen, or a layered window), there's nothing to be fullscreen or HDR on.
	FRHIViewportDesc AppliedDesc(Size, PixelFormat, false, FRHIViewportHDRDesc());

	if (SwapChain1)
	{
		BOOL bSwapChainFullscreen = FALSE;
		AppliedDesc.bFullScreen = SUCCEEDED(SwapChain1->GetFullscreenState(&bSwapChainFullscreen, nullptr)) && bSwapChainFullscreen;

		// EnableHDR only gets the swap chain to PQ if the output supports it. G10 (FloatRGBA SDR) is still SDR.
		if (ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020)
		{
			AppliedDesc.HDR = FRHIViewportHDRDesc::HDR10();
		}
	}

	return AppliedDesc;
}

void FWindowsD3D12Viewport::Reconfigure(const FRHIViewportDesc& TargetDesc)
{
	Configure(TargetDesc);
}

void FWindowsD3D12Viewport::Configure(const FRHIViewportDesc& TargetDesc)
{
	check(IsInGameThread());
	check(TargetDesc.IsValid());

	if (bResizeInProgress)
	{
		return;
	}

	bResizeInProgress = true;
	ON_SCOPE_EXIT
	{
		bResizeInProgress = false;
	};

	FD3D12Adapter* Adapter = GetParentAdapter();

#if !UE_BUILD_SHIPPING
	if (RHIConsoleVariables::LogViewportEvents)
	{
		const FString& ThreadName = FThreadManager::GetThreadName(FPlatformTLS::GetCurrentThreadId());
		UE_LOGF(LogD3D12RHI, Log, "Thread %ls: Resize Viewport, %ls", *ThreadName, *GetStateString());
	}
#endif

	TargetHDR = TargetDesc.HDR;

	// The desc as last applied. Not updated until the end of this function.
	const FRHIViewportDesc CurrentDesc = GetDesc();

	// Log relevant state changes, makes it easier to track/reproduce crashes
	const bool bLogEvent =
		(bTargetFullscreen != TargetDesc.bFullScreen) ||
		(bTargetFullscreen && TargetDesc.Size != CurrentDesc.Size);

	FString OldState;
	if (bLogEvent)
	{
		OldState = GetStateString();
	}

	// Flush the outstanding GPU work and wait for it to complete.
	FlushRenderingCommands();
	Adapter->BlockUntilIdle();

#if UE_TASK_TIMING_ENABLE
	bool bWasTrackingFlips = StopFlipTracking();
	ON_SCOPE_EXIT
	{
		if (bWasTrackingFlips)
		{
			StartFlipTracking();
		}
	};
#endif

	// Unbind any dangling references to resources.
	for (uint32 GPUIndex : FRHIGPUMask::All())
	{
		FD3D12Device* Device = Adapter->GetDevice(GPUIndex);
		Device->GetDefaultCommandContext().ClearState(FD3D12ContextCommon::EClearStateMode::TransientOnly);
	}

	if (IsValidRef(CustomPresent))
	{
		CustomPresent->OnBackBufferResize();
	}

	{
		auto ReleaseBackBufferTexture = [](TRefCountPtr<FD3D12Texture>&Texture)
		{
			if (IsValidRef(Texture))
			{
				// Tell the back buffer to delete immediately so that we can call resize.
				for (FD3D12Texture& SubResource : *Texture)
				{
					SubResource.GetResource()->DoNotDeferDelete();
				}
			}

			Texture.SafeRelease();
			check(Texture == nullptr);
		};

		for (uint32 Index = 0; Index < NumBackBuffers; Index++)
		{
			ReleaseBackBufferTexture(BackBuffers[Index].Texture);
		}
	}

	// Flush the outstanding GPU work and wait for it to complete.
	FlushRenderingCommands();
	Adapter->BlockUntilIdle();

	// Reset the full screen lost because we are resizing and handling fullscreen state change and full recreation of back buffers already
	// We don't want to call resize again, which could happen during ConditionalResetSwapChain otherwise
	bFullscreenLost = false;

	const uint32 SizeX = TargetDesc.Size.X;
	const uint32 SizeY = TargetDesc.Size.Y;
	const EPixelFormat PixelFormat = TargetDesc.PixelFormat;

	if (CurrentDesc.Size != TargetDesc.Size || CurrentDesc.PixelFormat != PixelFormat)
	{
		if (bNeedSwapChain)
		{
			if (TargetDesc.bFullScreen)
			{
				const DXGI_MODE_DESC BufferDesc = SetupDXGI_MODE_DESC(SizeX, SizeY, PixelFormat);
				if (FAILED(SwapChain1->ResizeTarget(&BufferDesc)))
				{
					ConditionalResetSwapChain(true);
				}
			}
		}
	}

	if (bTargetFullscreen != TargetDesc.bFullScreen)
	{
		bTargetFullscreen = TargetDesc.bFullScreen;

		// Without a swap chain there's no fullscreen state to change, so the viewport stays valid.
		if (bNeedSwapChain)
		{
			bIsValid = false;

			// Use ConditionalResetSwapChain to call SetFullscreenState, to handle the failure case.
			// Ignore the viewport's focus state; since Resize is called as the result of a user action we assume authority without waiting for Focus.
			ConditionalResetSwapChain(true);

			if (!bTargetFullscreen)
			{
				// When exiting fullscreen, make sure that the window has the correct size. This is necessary in the following scenario:
				//	* we enter exclusive fullscreen with a resolution lower than the monitor's native resolution, or from windowed with a window size smaller than the screen
				//	* the application loses focus, so Slate asks us to switch to Windowed Fullscreen (see FSlateRenderer::IsViewportFullscreen)
				//	* InSizeX and InSizeY are given to us as the monitor resolution, so we resize the buffers to the correct resolution below (in ResizeInternal)
				//	* however, the target still has the smaller size, because Slate doesn't know it has to resize the window too (as far as it's concerned, it's already the right size)
				//	* therefore, we need to call ResizeTarget, which in windowed mode behaves like SetWindowPos.
				const DXGI_MODE_DESC BufferDesc = SetupDXGI_MODE_DESC(SizeX, SizeY, PixelFormat);
				SwapChain1->ResizeTarget(&BufferDesc);
			}
		}
	}

	ResizeInternal(TargetDesc.Size, PixelFormat);

	if (TargetDesc.HDR.bEnabled)
	{
		EnableHDR();
	}
	else
	{
		ShutdownHDR(PixelFormat);
	}

	UpdateViewportDesc(GetAppliedDesc(TargetDesc.Size, PixelFormat));

	if (bLogEvent)
	{
		UE_LOGF(LogD3D12RHI, Log, "Swapchain Resized:\n\tBefore: %ls\n\tAfter: %ls", *OldState, *GetStateString());
	}
}

void FWindowsD3D12Viewport::ResizeInternal(FIntPoint Size, EPixelFormat PixelFormat)
{
	const uint32 SizeX = Size.X;
	const uint32 SizeY = Size.Y;

	FD3D12Adapter* Adapter = GetParentAdapter();

	InitializeBackBufferArrays();

	UINT SwapChainFlags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
	if (bAllowTearing)
	{
		SwapChainFlags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
	}
	if (bFrameLatencyWaitableObject)
	{
		SwapChainFlags |= DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
	}

#if WITH_MGPU
	if (GNumExplicitGPUsForRendering > 1)
	{
		TArray<ID3D12CommandQueue*> CommandQueues;
		TArray<uint32> NodeMasks;

		for (uint32 Index = 0; Index < NumBackBuffers; Index++)
		{
			// When BackbufferMultiGPUBinding == INDEX_NONE, cycle through each GPU.
			BackBuffers[Index].GPUIndex = BackbufferMultiGPUBinding == INDEX_NONE ? (Index % GNumExplicitGPUsForRendering) : BackbufferMultiGPUBinding;
		}

		// Select the GPU for each element in the swapchain 
		for (uint32 Index = 0; Index < NumBackBuffers; Index++)
		{
			FD3D12Device* Device = Adapter->GetDevice(BackBuffers[Index].GPUIndex);

			CommandQueues.Add(Device->GetQueue(ED3D12QueueType::Direct).D3DCommandQueue);
			NodeMasks.Add(Device->GetGPUMask().GetNative());
		}

		if (SwapChain3)
		{
			VERIFYD3D12RESULT_EX(SwapChain3->ResizeBuffers1(NumBackBuffers, SizeX, SizeY, UE::DXGIUtilities::GetSwapChainFormat(PixelFormat), SwapChainFlags, NodeMasks.GetData(), (IUnknown**)CommandQueues.GetData()), Adapter->GetD3DDevice());
		}

		for (uint32 Index = 0; Index < NumBackBuffers; Index++)
		{
			FD3D12Device* Device = Adapter->GetDevice(BackBuffers[Index].GPUIndex);

			check(BackBuffers[Index].Texture.GetReference() == nullptr);
			BackBuffers[Index].Texture = GetSwapChainSurface(Device, PixelFormat, SizeX, SizeY, SwapChain1, Index);

			// ResizeBuffers1 fails while a back buffer is alive, so their deletion must not wait for extended resource lifetimes. The swap
			// chain buffer is wrapped by the link on its GPU, which is not the head link when that GPU is not the first.
			for (FD3D12Texture::FLinkedObjectIterator It(BackBuffers[Index].Texture.GetReference()); It; ++It)
			{
				It->DisableLifetimeExtension();
			}
		}
	}
	else
#endif // WITH_MGPU
	{
		if (SwapChain1)
		{
			VERIFYD3D12RESULT_LAMBDA(SwapChain1->ResizeBuffers(NumBackBuffers, SizeX, SizeY, UE::DXGIUtilities::GetSwapChainFormat(PixelFormat), SwapChainFlags), Adapter->GetD3DDevice(), [this]
			{
				return GetStateString();
			});
		}

		FD3D12Device* Device = Adapter->GetDevice(0);
		for (uint32 i = 0; i < NumBackBuffers; ++i)
		{
			check(BackBuffers[i].Texture.GetReference() == nullptr);
			// ResizeBuffers fails while a back buffer is alive, so their deletion must not wait for extended resource lifetimes.
			BackBuffers[i].Texture = GetSwapChainSurface(Device, PixelFormat, SizeX, SizeY, SwapChain1, i);
			BackBuffers[i].Texture->DisableLifetimeExtension();
		}
	}

	uint32 CurrentBackBufferIndex = 0;

	if (SwapChain3)
	{
		CurrentBackBufferIndex = SwapChain3->GetCurrentBackBufferIndex();
	}

	SetBackBufferIndex_RHIThread(CurrentBackBufferIndex);

	// Create dummy back buffer which always reference to the actual RHI thread back buffer - can't be bound directly to D3D12
	DummyBackBuffer_RenderThread = CreateDummyBackBufferTextures(Adapter, PixelFormat, SizeX, SizeY);
}

void* FWindowsD3D12Viewport::GetNativeSwapChain() const
{
	return SwapChain1;
}

void* FWindowsD3D12Viewport::GetNativeBackBufferTexture() const
{
	return GetBackBuffer_RHIThread()->GetResource();
}

void* FWindowsD3D12Viewport::GetNativeBackBufferRT() const
{
	return GetBackBuffer_RHIThread()->GetRenderTargetView(0, 0);
}

void FWindowsD3D12Viewport::SetCustomPresent(FRHICustomPresent* InCustomPresent)
{
	CustomPresent = InCustomPresent;
}

FRHICustomPresent* FWindowsD3D12Viewport::GetCustomPresent() const
{
	return CustomPresent;
}

/** Update the expected next present GPU back buffer index from RenderThread point of view */
void FWindowsD3D12Viewport::AdvanceExpectedBackBufferIndex_RenderThread(bool bPresent)
{
	bool bNeedsNativePresent = IsValidRef(CustomPresent) ? 
		CustomPresent->NeedsNativePresent() || CustomPresent->NeedsAdvanceBackbuffer() : bPresent;

	if (bNeedsNativePresent && IsPresentAllowed())
	{
#if WITH_MGPU
		FScopeLock Lock(&ExpectedBackBufferIndexLock);
#endif

		SetBackBufferIndex_RenderThread(ExpectedBackBufferIndex_RenderThread + 1);

#if !UE_BUILD_SHIPPING
		if (RHIConsoleVariables::LogViewportEvents)
		{
			const FString ThreadName(FThreadManager::Get().GetThreadName(FPlatformTLS::GetCurrentThreadId()));
			UE_LOGF(LogD3D12RHI, Log, "Thread %ls: Incrementing Expected RenderThread back buffer index of viewport: %#016llx to value: %u", *ThreadName, this, ExpectedBackBufferIndex_RenderThread);
		}
#endif
	}
}

FString FWindowsD3D12Viewport::GetStateString()
{
	const FRHIViewportDesc& Desc = GetDesc();
	return FString::Printf(
		TEXT("Viewport=0x%p, Num=%d, Size=(%d,%d), PF=%d, DXGIFormat=0x%x, Fullscreen=%d, HDR=%d, AllowTearing=%d"),
		this,
		NumBackBuffers, Desc.Size.X, Desc.Size.Y, static_cast<int32>(Desc.PixelFormat),
		static_cast<int32>(UE::DXGIUtilities::GetSwapChainFormat(Desc.PixelFormat)),
		static_cast<int32>(Desc.bFullScreen),
		static_cast<int32>(Desc.HDR.bEnabled),
		static_cast<int32>(bAllowTearing)
	);
}

static bool IsTransientPresentationError(HRESULT Result)
{
	return Result == E_INVALIDARG ||
		   Result == DXGI_ERROR_INVALID_CALL;
}

FD3D12Texture* FWindowsD3D12Viewport::GetBackBuffer_RHIThread() const
{
	return CurrentBackBuffer_RHIThread->Texture;
}

#if UE_TASK_TIMING_ENABLE
static TAutoConsoleVariable<bool> CVarPresentHold(
	TEXT("r.FramePacing.D3D12RHI.PresentHold"),
	true,
	TEXT("Whether to allow the present hold fence for paced frames when vsync is disabled. ")
	TEXT("This blocks the GPU graphics queue on a fence until the frame deadline."),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarPresentHoldMaxMs(
	TEXT("r.FramePacing.D3D12RHI.PresentHold.MaxMs"),
	100.000f,
	TEXT("A present whose deadline is further away than this many milliseconds is not held: the deadline is taken to be bogus."),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarPresentHoldMinMs(
	TEXT("r.FramePacing.D3D12RHI.PresentHold.MinMs"),
	0.050f,
	TEXT("A present whose deadline is less than this many milliseconds away is not held: the frame is late, and flips at once."),
	ECVF_RenderThreadSafe
);
#endif

bool FWindowsD3D12Viewport::EndRendering(FD3D12CommandContextBase& ContextBase, const FRHIPresentArgsWithStats& InPresentArgs)
{
	if (!IsPresentAllowed() || !InPresentArgs.bPresent )
	{
		bLastFramePresented = false;
		return false;
	}
	
	bLastFramePresented = true;

	check(ContextBase.GetParentAdapter() == GetParentAdapter());

	const bool bCustomPresent = IsValidRef(CustomPresent);
	bool bNeedNativePresent = true;
	bool bNativelyPresented = false;

	if (CheckSwapChain())
	{
	#if UE_TASK_TIMING_ENABLE
		if (!InPresentArgs.bLockToVsync && InPresentArgs.DeadlineCycles.IsSet() && CVarPresentHold.GetValueOnAnyThread())
		{
			// We don't want the frame to flip before the deadline. Insert a fence wait on the graphics queue
			// to stall the GPU until the deadline has arrived. The fence is signalled by a dedicated CPU thread.

			const double RemainingMs = double(int64(*InPresentArgs.DeadlineCycles) - int64(FPlatformTime::Cycles64())) * FPlatformTime::GetSecondsPerCycle64() * 1000.0;
			if (RemainingMs > double(CVarPresentHoldMinMs.GetValueOnAnyThread()) && RemainingMs < double(CVarPresentHoldMaxMs.GetValueOnAnyThread()))
			{
				FD3D12DynamicRHI::FD3D12ScheduledFence ScheduledFence = FD3D12DynamicRHI::GetD3DRHI()->ScheduleFence(*InPresentArgs.DeadlineCycles);
				if (ScheduledFence.Fence)
				{
					// No breadcrumb around the wait: its end timestamp would open a command list after the hold, which would become the frame's
					// GPU complete node, so the flip would be timed from the hold's release rather than from the end of rendering.
					FD3D12CommandContext* Context = ContextBase.GetSingleDeviceContext(0);
					Context->WaitManualFence(ScheduledFence.Fence, ScheduledFence.Value, nullptr);
				}
			}
		}
	#endif

		SyncToSubmissionThread(ContextBase);
		
		int32 SyncInterval = InPresentArgs.bLockToVsync ? RHIGetSyncInterval() : 0;

		if (bCustomPresent)
		{
			SCOPE_CYCLE_COUNTER(STAT_D3D12CustomPresentTime);
			// Give to the CustomPresent::Present the opportunity to use the RHIContext from the RHIThread
			// CustomPresent::Present can decide to change the SyncInterval to toggle the Vsync
			bNeedNativePresent = CustomPresent->Present(this, ContextBase, SyncInterval);
		}

		if (bNeedNativePresent)
		{
			static constexpr uint32 MaxPresentFailures = 5;

			if (InPresentArgs.PresentBeginLatencyCallback)
			{
				InPresentArgs.PresentBeginLatencyCallback();
			}

			// Present the back buffer to the viewport window.
			// In case presentation failures are transient, don't fault on the first one.
			HRESULT Result = PresentInternal(SyncInterval);
			if (SUCCEEDED(Result))
			{
				CheckedPresentFailureCounter = 0;

			#if UE_TASK_TIMING_ENABLE
				if (FlipState)
				{
					ContextBase.AddFlipRequest(MakeShared<FD3D12FlipRequest>(FlipState.ToSharedRef(), TOptional<FRHIPresentArgsWithStats>(InPresentArgs), RefreshPeriod * SyncInterval));
				}
			#endif
			}
			else if (!IsTransientPresentationError(Result) || ++CheckedPresentFailureCounter >= MaxPresentFailures)
			{
				VERIFYD3D12RESULT_LAMBDA(Result, GetParentAdapter()->GetD3DDevice(), [this]
				{
					return GetStateString();
				});
			}
			else
			{
				UE_LOGF(
					LogD3D12RHI, Error,
					"Swapchain presentation try %u/%u failed with HR(0x%x): %ls",
					CheckedPresentFailureCounter, MaxPresentFailures,
					Result, *GetStateString()
				);
			}

			if (InPresentArgs.PresentEndLatencyCallback)
			{
				InPresentArgs.PresentEndLatencyCallback();
			}

			bNativelyPresented = true;
		}

		if (bCustomPresent)
		{
			CustomPresent->PostPresent();
		}

		if (bNativelyPresented || (bCustomPresent && CustomPresent->NeedsAdvanceBackbuffer()))
		{
			// Increment back buffer
			if (bNativelyPresented && SwapChain3)
			{
				SetBackBufferIndex_RHIThread(SwapChain3->GetCurrentBackBufferIndex());
			}
			else
			{
				SetBackBufferIndex_RHIThread(CurrentBackBufferIndex_RHIThread + 1);
			}

		#if !UE_BUILD_SHIPPING
			if (RHIConsoleVariables::LogViewportEvents)
			{
				const FString& ThreadName = FThreadManager::GetThreadName(FPlatformTLS::GetCurrentThreadId());
				UE_LOGF(LogD3D12RHI, Log, "Thread %ls: Incrementing RHIThread back buffer index of viewport: %#016llx to value: %u BackBuffer %#016llx", *ThreadName, this, CurrentBackBufferIndex_RHIThread, CurrentBackBuffer_RHIThread->Texture.GetReference());
			}
		#endif
		}
	}

	return bNativelyPresented;
}

bool FWindowsD3D12Viewport::CheckSwapChain()
{
	// We can't call Present if !bIsValid, as it waits a window message to be processed, but the main thread may not be pumping the message handler.
	if (bIsValid && SwapChain1.IsValid())
	{
		// Check if the viewport's swap chain has been invalidated by DXGI.
		BOOL bSwapChainFullscreenState;
		TRefCountPtr<IDXGIOutput> SwapChainOutput;
		SwapChain1->GetFullscreenState(&bSwapChainFullscreenState, SwapChainOutput.GetInitReference());
		// Can't compare BOOL with bool...
		if ((!!bSwapChainFullscreenState) != GetDesc().bFullScreen)
		{
			bFullscreenLost = true;
			bIsValid = false;
		}
	}

	if (!bIsValid)
	{
#if WITH_MGPU
		// Present failed so current expected GPU index will not match anymore, so patch up expected back buffer index
		// Warning: Present is skipped for this frame but could cause a black screen for the next frame as well
		FScopeLock Lock(&ExpectedBackBufferIndexLock);
		SetBackBufferIndex_RenderThread((ExpectedBackBufferIndex_RenderThread == 0) ? NumBackBuffers - 1 : ExpectedBackBufferIndex_RenderThread - 1);
#endif // WITH_MGPU
		return false;
	}

	return true;
}

HRESULT FWindowsD3D12Viewport::PresentInternal(int32 SyncInterval)
{
	UINT Flags = 0;

	if(!SyncInterval && !GetDesc().bFullScreen && bAllowTearing)
	{
		Flags |= DXGI_PRESENT_ALLOW_TEARING;
	}

	FThreadHeartBeat::Get().PresentFrame();

	if (SwapChain1)
	{
		// Ignore time spent waiting in Present. This function blocks based on GPU progress and space in the swap chain.
		FRenderThreadIdleScope Scope(ERenderThreadIdleTypes::WaitingForGPUPresent);

	#if UE_TASK_TIMING_ENABLE == 0
		if (FrameLatencyWaitableObject)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(D3D12_FrameLatencyWait);
			WaitForSingleObject(FrameLatencyWaitableObject, INFINITE);
		}
	#endif

		HRESULT PresentHR;
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(D3D12_Present);
			PresentHR = SwapChain1->Present(SyncInterval, Flags);
		}

		UINT PresentID;
		if (SUCCEEDED(SwapChain1->GetLastPresentCount(&PresentID)))
		{
			// Assuming Next PresentID == Current PresentID + 1 , this might be not true in some cases
			GRHIPresentCounter = PresentID + 1;
		}
		else
		{
			GRHIPresentCounter++;
		}

		return PresentHR;
	}

	return S_OK;
}

void FWindowsD3D12Viewport::EnableHDR()
{
	EnsureColorSpace(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
}

void FWindowsD3D12Viewport::ShutdownHDR(EPixelFormat PixelFormat)
{
	// Make sure to set the appropriate color space even if GRHISupportsHDROutput is false because we 
	// might have toggled HDR on and off in the windows settings
	if (PixelFormat == PF_FloatRGBA)
	{
		// Per DXGI spec, float-valued swapchains must contain linear data.
		// The swapchain color space must therefore be G10 instead of G22.
		EnsureColorSpace(DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709);
	}
	else
	{
		EnsureColorSpace(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
	}
}

bool FWindowsD3D12Viewport::CurrentOutputSupportsHDR() const
{
	// Default to no support.
	bool bOutputSupportsHDR = false;

	if (SwapChain4.GetReference())
	{
		// Output information is cached on the DXGI Factory. If it is stale we need to create
		// a new factory which will re-enumerate the displays.
		FD3D12Adapter* Adapter = GetParentAdapter();
		IDXGIFactory2* DxgiFactory2 = Adapter->GetDXGIFactory2();
		if (DxgiFactory2)
		{
			if (!DxgiFactory2->IsCurrent())
			{
				Adapter->CreateDXGIFactory(false);
			}

			check(Adapter->GetDXGIFactory2()->IsCurrent());

			// Get information about the display we are presenting to.
			TRefCountPtr<IDXGIOutput> Output;
			VERIFYD3D12RESULT(SwapChain4->GetContainingOutput(Output.GetInitReference()));

			TRefCountPtr<IDXGIOutput6> Output6;
			if (SUCCEEDED(Output->QueryInterface(IID_PPV_ARGS(Output6.GetInitReference()))))
			{
				DXGI_OUTPUT_DESC1 OutputDesc;
				VERIFYD3D12RESULT(Output6->GetDesc1(&OutputDesc));

				// Check for HDR support on the display.
				bOutputSupportsHDR = (OutputDesc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
			}
		}
	}

	return bOutputSupportsHDR;
}

static const FString GetDXGIColorSpaceString(DXGI_COLOR_SPACE_TYPE ColorSpace)
{
	switch (ColorSpace)
	{
	case DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709:
		return TEXT("RGB_FULL_G22_NONE_P709");
	case DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709:
		return TEXT("RGB_FULL_G10_NONE_P709");
	case DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020:
		return TEXT("RGB_FULL_G2084_NONE_P2020");
	case DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P2020:
		return TEXT("RGB_FULL_G22_NONE_P2020");
	default:
		break;
	}

	return FString::FromInt(ColorSpace);
};

void FWindowsD3D12Viewport::EnsureColorSpace(DXGI_COLOR_SPACE_TYPE NewColorSpace)
{
	if (!SwapChain4.GetReference())
	{
		return;
	}

	if (ColorSpace != NewColorSpace)
	{
		uint32 ColorSpaceSupport = 0;
		HRESULT hr = SwapChain4->CheckColorSpaceSupport(NewColorSpace, &ColorSpaceSupport);
		FString NewColorSpaceName = GetDXGIColorSpaceString(NewColorSpace);
		if (SUCCEEDED(hr) && ((ColorSpaceSupport & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) != 0))
		{
			VERIFYD3D12RESULT(SwapChain4->SetColorSpace1(NewColorSpace));
			UE_LOGF(LogD3D12RHI, Verbose, "Setting color space on swap chain (%p): %ls", SwapChain4.GetReference(), *NewColorSpaceName);
			ColorSpace = NewColorSpace;
		}
		else
		{
			UE_LOGF(LogD3D12RHI, Error, "Warning: unable to set color space %ls to the swapchain: verify EDisplayOutputFormat / swapchain format", *NewColorSpaceName);
		}
	}
}

bool FWindowsD3D12Viewport::IsPresentAllowed()
{
	return !FD3D12DynamicRHI::GetD3DRHI()->RHIIsRenderingSuspended();
}

void FD3D12DynamicRHI::RHIGetDisplaysInformation(FDisplayInformationArray& OutDisplayInformation)
{
	OutDisplayInformation.Append(DisplayList);
}

#if UE_TASK_TIMING_ENABLE
void FWindowsD3D12Viewport::StartFlipTracking()
{
	if (!FlipThread && FlipState)
	{
		FlipThread = new FD3D12ViewportFlipThread(FrameLatencyWaitableObject, FlipState.ToSharedRef());
	}
}

bool FWindowsD3D12Viewport::StopFlipTracking()
{
	if (FlipThread && FlipState)
	{
		check(FlipState);

		FlipThread->Shutdown(FlipState->NextFlipCount);
		FlipThread = nullptr;
		return true;
	}

	return false;
}

void FWindowsD3D12Viewport::UpdateFlipTrackingDisplay(bool bForce)
{
	if (!FlipState)
	{
		return;
	}

	// Moving the window to another monitor doesn't resize it, so check each tick.
	HMONITOR Monitor = MonitorFromWindow(WindowHandle, MONITOR_DEFAULTTONEAREST);
	if (!bForce && Monitor == FlipTrackingMonitor)
	{
		return;
	}

	FlipTrackingMonitor = Monitor;

	auto ToCycles = [](double Seconds)
	{
		return uint64(Seconds / FPlatformTime::GetSecondsPerCycle64());
	};

	MONITORINFOEXW MonitorInfo = {};
	MonitorInfo.cbSize = sizeof(MonitorInfo);
	if (Monitor && GetMonitorInfoW(Monitor, &MonitorInfo))
	{
		// The display config has the exact rational rate (e.g. 59.94 Hz), where EnumDisplaySettings rounds to an integer.
		UINT32 NumPaths = 0;
		UINT32 NumModes = 0;
		TArray<DISPLAYCONFIG_PATH_INFO> Paths;
		TArray<DISPLAYCONFIG_MODE_INFO> Modes;
		LONG Result;

		do
		{
			Result = GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &NumPaths, &NumModes);
			if (Result != ERROR_SUCCESS)
			{
				break;
			}

			Paths.SetNum(NumPaths);
			Modes.SetNum(NumModes);
			Result = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &NumPaths, Paths.GetData(), &NumModes, Modes.GetData(), nullptr);
		} while (Result == ERROR_INSUFFICIENT_BUFFER);

		if (Result == ERROR_SUCCESS)
		{
			for (UINT32 PathIndex = 0; PathIndex < NumPaths; ++PathIndex)
			{
				DISPLAYCONFIG_PATH_INFO const& Path = Paths[PathIndex];

				DISPLAYCONFIG_SOURCE_DEVICE_NAME SourceName = {};
				SourceName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
				SourceName.header.size = sizeof(SourceName);
				SourceName.header.adapterId = Path.sourceInfo.adapterId;
				SourceName.header.id = Path.sourceInfo.id;

				DISPLAYCONFIG_RATIONAL const& Rate = Path.targetInfo.refreshRate;
				if (DisplayConfigGetDeviceInfo(&SourceName.header) == ERROR_SUCCESS
					&& FCString::Strcmp(MonitorInfo.szDevice, SourceName.viewGdiDeviceName) == 0
					&& Rate.Numerator != 0 && Rate.Denominator != 0)
				{
					RefreshPeriod = ToCycles(double(Rate.Denominator) / double(Rate.Numerator));
					return;
				}
			}
		}

		DEVMODEW Mode = {};
		Mode.dmSize = sizeof(Mode);
		if (EnumDisplaySettingsW(MonitorInfo.szDevice, ENUM_CURRENT_SETTINGS, &Mode) && Mode.dmDisplayFrequency > 1)
		{
			RefreshPeriod = ToCycles(1.0 / Mode.dmDisplayFrequency);
			return;
		}
	}

	RefreshPeriod = ToCycles(1.0 / FMath::Max(FPlatformMisc::GetMaxRefreshRate(), 1));
}
#endif

FViewportRHIRef FD3D12DynamicRHI::RHICreateViewport(const FRHIViewportCreateDesc& CreateDesc)
{
	check(IsInGameThread());
	return new FWindowsD3D12Viewport(&GetAdapter(), CreateDesc, D3D12RHI::GD3D12NumViewportBuffers);
}

#include "Windows/HideWindowsPlatformTypes.h"
