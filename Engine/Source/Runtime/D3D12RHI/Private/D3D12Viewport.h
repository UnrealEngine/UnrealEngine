// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	D3D12Viewport.h: D3D viewport RHI definitions.
=============================================================================*/

#pragma once

#include "D3D12RHICommon.h"
#include "D3D12Texture.h"
#include "D3D12Submission.h"
#include "HAL/Event.h"
#include "HAL/Runnable.h"
#include "MultiGPU.h"
#include "RHIResources.h"
#include "Templates/RefCounting.h"
#include "DXGIUtilities.h"

class FD3D12Texture;
class FD3D12UnorderedAccessView_RHI;

class FD3D12SyncPoint;
using FD3D12SyncPointRef = TRefCountPtr<FD3D12SyncPoint>;

namespace D3D12RHI
{
#if !UE_BUILD_SHIPPING
	namespace RHIConsoleVariables
	{
		// D3D12.LogViewportEvents
		extern int32 LogViewportEvents;
	}
#endif
}

/** Creates a FD3D12Texture to represent a viewport's back buffer resource. */
FD3D12Texture* CreateBackBufferTexture(FD3D12Device* Parent, EPixelFormat PixelFormat, uint32 BackBufferIndex, TRefCountPtr<ID3D12Resource> BackBufferResource, ETextureCreateFlags AdditionalFlags = ETextureCreateFlags::None);

#if UE_TASK_TIMING_ENABLE

class FD3D12ViewportFlipState;

struct FD3D12FlipDetails
{
	uint64 Timestamp;
	uint64 FlipCount;
	TSharedRef<FD3D12ViewportFlipState> FlipState;
};

class FD3D12ViewportFlipState
{
public:
	static TSharedPtr<FD3D12ViewportFlipState> Create();

	~FD3D12ViewportFlipState();

	const UE::Tasks::Timing::FStageId PresentStage;
	const int32 SwapchainIndex;

	TSpscQueue<FD3D12FlipDetails> CompletedFlips;
	UE::Tasks::Timing::FNodeHandle PreviousNode;

	uint64 NextFlipCount = 0;

	// Of the window's current monitor, in FPlatformTime::Cycles64() units. Written by the game thread.
	std::atomic<uint64> RefreshPeriod { 0 };

	bool bFirstFlipConsumed = false;

private:
	FD3D12ViewportFlipState(UE::Tasks::Timing::FStageId PresentStage, int32 SwapchainIndex);
};

#endif

class FD3D12Viewport : public FRHIViewport, public FD3D12AdapterChild
{
public:

	// Lock viewport windows association and back buffer destruction because of possible crash inside DXGI factory during a call to MakeWindowAssociation
	// Backbuffer release will wait on the call to MakeWindowAssociation while this will fail internally with 'The requested operation is not implemented.' in KernelBase.dll
	// Reported & known problem in DXGI and will be fixed with future release but DXGI is not part of the Agility SDK so a code side fix is needed for now.
	static FCriticalSection DXGIBackBufferLock;

	FD3D12Viewport(class FD3D12Adapter* InParent, const FRHIViewportCreateDesc& CreateDesc);

	/** Creates the platform's viewport. Defined by each platform. */
	static FD3D12Viewport* Create(class FD3D12Adapter* InParent, const FRHIViewportCreateDesc& CreateDesc, uint32 InNumBackBuffers);

	virtual void Init() = 0;

	/** Applies TargetDesc to the viewport, then stores the desc that was actually applied (see GetDesc()). Game thread. */
	virtual void Reconfigure(const FRHIViewportDesc& TargetDesc) = 0;

	/**
	 * If the swap chain has been invalidated by DXGI, resets the swap chain to the expected state; otherwise, does nothing.
	 * Called once/frame by the game thread on all viewports.
	 * @param bIgnoreFocus - Whether the reset should happen regardless of whether the window is focused.
	 */
	virtual void ConditionalResetSwapChain(bool bIgnoreFocus) = 0;

	/** Presents the swap chain.
	 * Returns true if Present was done by Engine.
	 */
	virtual bool EndRendering(class FD3D12CommandContextBase& Context, const FRHIPresentArgsWithStats& InPresentArgs) = 0;

	virtual FD3D12Texture* GetBackBuffer_RenderThread() const = 0;
	virtual FD3D12Texture* GetBackBuffer_RHIThread() const = 0;

#if WITH_MGPU
	virtual uint32 GetNextPresentGPUIndex() const = 0;
#endif // WITH_MGPU

	virtual void WaitForFrameEventCompletion() override;
	virtual void IssueFrameEvent() override;

	virtual void* GetNativeWindow(void** AddParam = nullptr) const override { return (void*)WindowHandle; }

	/** Advance and get the next present GPU index */
	virtual void AdvanceExpectedBackBufferIndex_RenderThread(bool bPresent) = 0;

	virtual void OnResumeRendering() {}
	virtual void OnSuspendRendering() {}

#if UE_TASK_TIMING_ENABLE
	// Re-reads the display refresh period if the window has moved to another monitor, or always if bForce. Game thread.
	virtual void UpdateFlipTrackingDisplay(bool bForce) {}
#endif

protected:
	void SyncToSubmissionThread(FD3D12CommandContextBase& ContextBase);

	const HWND WindowHandle;

private:
	/** A fence value used to track the GPU's progress. */
	TArray<FD3D12SyncPointRef> FrameSyncPoints;
};

template<>
struct TD3D12ResourceTraits<FRHIViewport>
{
	typedef FD3D12Viewport TConcreteType;
};