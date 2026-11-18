// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	WindowsD3D12Viewport.h: Windows D3D viewport RHI definitions.
=============================================================================*/

#pragma once

#include "D3D12Viewport.h"

class FWindowsD3D12Viewport final : public FD3D12Viewport
{
public:
	FWindowsD3D12Viewport(class FD3D12Adapter* InParent, const FRHIViewportCreateDesc& CreateDesc, uint32 InNumBackBuffers);

	virtual void Init() override;

	virtual ~FWindowsD3D12Viewport();

	virtual void Reconfigure(const FRHIViewportDesc& TargetDesc) override;

	virtual void ConditionalResetSwapChain(bool bIgnoreFocus) override;

	virtual bool EndRendering(class FD3D12CommandContextBase& Context, const FRHIPresentArgsWithStats& InPresentArgs) override;

	virtual FD3D12Texture* GetBackBuffer_RenderThread() const override
	{
		check(IsInRenderingThread());
		return DummyBackBuffer_RenderThread;
	}

	virtual FD3D12Texture* GetBackBuffer_RHIThread() const override;

#if WITH_MGPU
	virtual uint32 GetNextPresentGPUIndex() const override
	{
		FScopeLock Lock(&ExpectedBackBufferIndexLock);
		return BackBuffers[ExpectedBackBufferIndex_RenderThread].GPUIndex;
	}
#endif // WITH_MGPU

	virtual void* GetNativeSwapChain() const override;

	virtual void* GetNativeBackBufferTexture() const override;
	virtual void* GetNativeBackBufferRT() const override;

	virtual void SetCustomPresent(FRHICustomPresent* InCustomPresent) override;
	virtual FRHICustomPresent* GetCustomPresent() const override;

	uint32 GetNumBackBuffers() const { return NumBackBuffers; }

	/** Query the swap chain's current connected output for HDR support. */
	bool CurrentOutputSupportsHDR() const;

	virtual void AdvanceExpectedBackBufferIndex_RenderThread(bool bPresent) override;

	bool PresentedLastFrame(){ return bLastFramePresented; }

#if UE_TASK_TIMING_ENABLE
	virtual void UpdateFlipTrackingDisplay(bool bForce) override;
#endif

private:
	bool IsPresentAllowed();
	bool CheckSwapChain();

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
	void FinalDestroyInternal();
	void ClearPresentQueue();

#if UE_TASK_TIMING_ENABLE
	void StartFlipTracking();
	bool StopFlipTracking();
#endif

	// Determine how deep the swapchain should be
	void InitializeBackBufferArrays();

	/** Enable HDR meta data transmission and set the necessary color space. */
	void EnableHDR();

	/** Disable HDR meta data transmission and set the necessary color space for back buffers of the given format. */
	void ShutdownHDR(EPixelFormat PixelFormat);

	/** Ensure the correct color space is set on the swap chain */
	void EnsureColorSpace(DXGI_COLOR_SPACE_TYPE NewColorSpace);

	void SetBackBufferIndex_RHIThread(uint32 Index)
	{
		CurrentBackBufferIndex_RHIThread = Index % NumBackBuffers;
		CurrentBackBuffer_RHIThread = &BackBuffers[CurrentBackBufferIndex_RHIThread];
	}

	void SetBackBufferIndex_RenderThread(uint32 Index)
	{
		ExpectedBackBufferIndex_RenderThread = Index % NumBackBuffers;
		CurrentBackBuffer_RenderThread = &BackBuffers[ExpectedBackBufferIndex_RenderThread];
	}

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
	bool bLastFramePresented = true;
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

	TRefCountPtr<IDXGISwapChain1> SwapChain1;
	TRefCountPtr<IDXGISwapChain2> SwapChain2;
	TRefCountPtr<IDXGISwapChain3> SwapChain3;
	TRefCountPtr<IDXGISwapChain4> SwapChain4;

	DXGI_COLOR_SPACE_TYPE ColorSpace = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;

	struct FBackBufferData
	{
		TRefCountPtr<FD3D12Texture> Texture;
#if WITH_MGPU
		uint32                      GPUIndex = 0;
#endif
	};

	uint32 NumBackBuffers = 0;
	TArray<FBackBufferData, TInlineAllocator<D3D12RHI_DEFAULT_NUM_BACKBUFFER>> BackBuffers;

	// Dummy back buffer texture which always references the current back buffer on the RHI thread
	TRefCountPtr<FD3D12Texture> DummyBackBuffer_RenderThread;

	FBackBufferData* CurrentBackBuffer_RHIThread = nullptr;
	FBackBufferData* CurrentBackBuffer_RenderThread = nullptr;

	uint32 CurrentBackBufferIndex_RHIThread = 0;
	uint32 ExpectedBackBufferIndex_RenderThread = 0;

	FCustomPresentRHIRef CustomPresent;

#if WITH_MGPU
	// Where INDEX_NONE cycles through the GPU, otherwise the GPU index.
	int32 BackbufferMultiGPUBinding = 0;

	// Can very rarely be modified on the RHI thread as well if present is skipped
	mutable FCriticalSection ExpectedBackBufferIndexLock;
#endif

};
