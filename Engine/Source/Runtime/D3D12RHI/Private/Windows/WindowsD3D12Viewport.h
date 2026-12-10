// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	WindowsD3D12Viewport.h: Windows D3D viewport RHI definitions.
=============================================================================*/

#pragma once

#include "D3D12Viewport.h"

class FWindowsD3D12Viewport final : public FD3D12Viewport
{
public:
	FWindowsD3D12Viewport(class FD3D12Adapter* InParent, const FRHIViewportCreateDesc& CreateDesc, uint32 InNumBackBuffers);

	virtual ~FWindowsD3D12Viewport();

	virtual void Reconfigure(const FRHIViewportDesc& TargetDesc) override;

	virtual void ConditionalResetSwapChain(bool bIgnoreFocus) override;

	virtual void EndDrawingViewport(FRHICommandListImmediate& RHICmdList, const FRHIPresentArgsWithStats& PresentArgs) override;

	virtual FD3D12Texture* GetBackBuffer_RenderThread() const override
	{
		check(IsInRenderingThread());
		return DummyBackBuffer_RenderThread;
	}

	virtual FD3D12Texture* GetBackBuffer_RHIThread() const override;

	virtual void WaitForFrameEventCompletion() override;
	virtual void IssueFrameEvent() override;

	virtual void* GetNativeSwapChain() const override;

	virtual void* GetNativeBackBufferTexture() const override;
	virtual void* GetNativeBackBufferRT() const override;

	virtual void SetCustomPresent(FRHICustomPresent* InCustomPresent) override;
	virtual FRHICustomPresent* GetCustomPresent() const override;

	/** Query the swap chain's current connected output for HDR support. */
	bool CurrentOutputSupportsHDR() const;

#if UE_TASK_TIMING_ENABLE
	virtual void UpdateFlipTrackingDisplay(bool bForce) override;
#endif

private:
	bool IsPresentAllowed();
	bool CheckSwapChain();

	bool EndRendering(FD3D12CommandContextBase& ContextBase, const FRHIPresentArgsWithStats& InPresentArgs);

	/** Applies TargetDesc to the swap chain, then stores the desc that was actually applied. Game thread. */
	void Configure(const FRHIViewportDesc& TargetDesc);

	/** Builds the viewport desc from the swap chain's actual state, for back buffers of the given size and format. */
	FRHIViewportDesc GetAppliedDesc(FIntPoint Size, EPixelFormat PixelFormat) const;

	FString GetStateString();

	FD3D12Texture* CreateDummyBackBufferTextures(FD3D12Adapter* InAdapter, EPixelFormat InPixelFormat, uint32 InSizeX, uint32 InSizeY);

	/**
	 * Presents the backbuffer to the viewport window.
	 * Returns the HRESULT for the call.
	 */
	HRESULT PresentInternal(int32 SyncInterval);

	void ResizeInternal(FIntPoint Size, EPixelFormat PixelFormat);

#if UE_TASK_TIMING_ENABLE
	void StartFlipTracking();
	bool StopFlipTracking();
#endif

	/** Enable HDR meta data transmission and set the necessary color space. */
	void EnableHDR();

	/** Disable HDR meta data transmission and set the necessary color space for back buffers of the given format. */
	void ShutdownHDR(EPixelFormat PixelFormat);

	/** Ensure the correct color space is set on the swap chain */
	void EnsureColorSpace(DXGI_COLOR_SPACE_TYPE NewColorSpace);

private:
	// The fullscreen state last requested. Game thread. GetDesc().bFullScreen is the state the swap chain is actually in;
	// the two differ while DXGI defers a fullscreen change (bIsValid is false until ConditionalResetSwapChain applies it).
	bool bTargetFullscreen = false;
	// The HDR state last requested. Game thread. GetDesc().HDR is what the swap chain's color space actually is, so
	// re-requests (fullscreen loss recovery) use this to retry HDR the swap chain previously declined.
	FRHIViewportHDRDesc TargetHDR;
	bool bFullscreenLost = false;
	bool bIsValid = true;
	bool bAllowTearing = true;
	bool bNeedSwapChain = false;
	bool bResizeInProgress = false;

	bool bFrameLatencyWaitableObject = false;
	HANDLE FrameLatencyWaitableObject = nullptr;

#if UE_TASK_TIMING_ENABLE
	TSharedPtr<FD3D12ViewportFlipState> FlipState;
	class FD3D12ViewportFlipThread* FlipThread = nullptr;

	// The monitor the refresh period was read from. Game thread.
	HMONITOR FlipTrackingMonitor = nullptr;
#endif

	uint32 CheckedPresentFailureCounter = 0;
	int32 CurrentBackBufferIndex_RHIThread = 0;

	TRefCountPtr<IDXGISwapChain1> SwapChain1;
	TRefCountPtr<IDXGISwapChain2> SwapChain2;
	TRefCountPtr<IDXGISwapChain3> SwapChain3;
	TRefCountPtr<IDXGISwapChain4> SwapChain4;

	DXGI_COLOR_SPACE_TYPE ColorSpace = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;

	TArray<TRefCountPtr<FD3D12Texture>, TInlineAllocator<D3D12RHI_DEFAULT_NUM_BACKBUFFER>> BackBuffers;

	// Dummy back buffer texture which always references the current back buffer on the RHI thread
	TRefCountPtr<FD3D12Texture> DummyBackBuffer_RenderThread;

	FCustomPresentRHIRef CustomPresent;

	// Of the window's current monitor, in FPlatformTime::Cycles64() units. Written by the game thread.
	std::atomic<uint64> RefreshPeriod { 0 };

private:
	/** A fence value used to track the GPU's progress. */
	TArray<FD3D12SyncPointRef> FrameSyncPoints;
};
