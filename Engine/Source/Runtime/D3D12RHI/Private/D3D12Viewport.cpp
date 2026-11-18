// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	D3D12Viewport.cpp: D3D viewport RHI implementation.
	=============================================================================*/

#include "D3D12Viewport.h"
#include "D3D12RHIPrivate.h"
#include "Misc/StringBuilder.h"
#include "RenderCore.h"
#include "HDRHelper.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "RHIUtilities.h"
#include "RHIFramePacing.h"
#include "ProfilingDebugging/AssetMetadataTrace.h"

namespace D3D12RHI
{
	/**
	 * RHI console variables used by viewports.
	 */
	namespace RHIConsoleVariables
	{
#if !UE_BUILD_SHIPPING
#if LOG_VIEWPORT_EVENTS
		int32 LogViewportEvents = 1;
#else
		int32 LogViewportEvents = 0;
#endif
		static FAutoConsoleVariableRef CVarLogViewportEvents(
			TEXT("D3D12.LogViewportEvents"),
			LogViewportEvents,
			TEXT("Log all the viewport events."),
			ECVF_RenderThreadSafe
		);
#endif
	};

	int32 GD3D12NumViewportBuffers = D3D12RHI_DEFAULT_NUM_BACKBUFFER;
	static FAutoConsoleVariableRef CVarD3D12NumViewportBuffers(
		TEXT("r.D3D12.NumViewportBuffers"),
		GD3D12NumViewportBuffers,
		TEXT("The number of viewport buffers to allocate for the RHI viewport."),
		ECVF_ReadOnly);
}
using namespace D3D12RHI;

FCriticalSection FD3D12Viewport::DXGIBackBufferLock;

#if UE_TASK_TIMING_ENABLE

// Present stage names in use by live viewports, by index: "Swapchain", "Swapchain 1", ...
static FCriticalSection GSwapchainIndicesCS;
static TBitArray<> GSwapchainIndicesInUse;

TSharedPtr<FD3D12ViewportFlipState> FD3D12ViewportFlipState::Create()
{
	FScopeLock Lock(&GSwapchainIndicesCS);

	int32 Index = GSwapchainIndicesInUse.FindAndSetFirstZeroBit();
	if (Index == INDEX_NONE)
	{
		Index = GSwapchainIndicesInUse.Add(true);
	}

	// Stages are de-duplicated by name, so each viewport needs its own.
	TStringBuilder<32> Name;
	Name << TEXT("Swapchain");
	if (Index > 0)
	{
		Name.Appendf(TEXT(" %d"), Index);
	}

	UE::Tasks::Timing::FStageId Stage = UE::Tasks::Timing::RegisterStage(UE::Tasks::Timing::EStageKind::Present, *Name);
	if (Stage == UE::Tasks::Timing::NoStage)
	{
		GSwapchainIndicesInUse[Index] = false;
		Index = INDEX_NONE;

		UE_LOGF(LogD3D12RHI, Warning, "Flip timing not enabled: no task timing stage is free for the viewport's swap chain.");
		return nullptr;
	}

	return MakeShareable(new FD3D12ViewportFlipState(Stage, Index));
}

FD3D12ViewportFlipState::FD3D12ViewportFlipState(UE::Tasks::Timing::FStageId InPresentStage, int32 InSwapchainIndex)
	: PresentStage(InPresentStage)
	, SwapchainIndex(InSwapchainIndex)
{
}

FD3D12ViewportFlipState::~FD3D12ViewportFlipState()
{
	UE::Tasks::Timing::UnregisterStage(PresentStage);

	if (SwapchainIndex != INDEX_NONE)
	{
		FScopeLock Lock(&GSwapchainIndicesCS);
		GSwapchainIndicesInUse[SwapchainIndex] = false;
	}
}

#endif // UE_TASK_TIMING_ENABLE

FD3D12Texture* CreateBackBufferTexture(FD3D12Device* Parent, EPixelFormat PixelFormat, uint32 BackBufferIndex, TRefCountPtr<ID3D12Resource> BackBufferResource, ETextureCreateFlags AdditionalFlags)
{
	FD3D12Adapter* Adapter = Parent->GetParentAdapter();

	FD3D12ResourceDesc BackBufferDesc = BackBufferResource->GetDesc();
	BackBufferDesc.bBackBuffer = true;

	FString Name = FString::Printf(TEXT("BackBuffer%d"), BackBufferIndex);
	
	ETextureCreateFlags SwapchainTextureCreateFlags = ETextureCreateFlags::RenderTargetable | ETextureCreateFlags::Presentable | ETextureCreateFlags::ResolveTargetable | AdditionalFlags;

	bool const bQuadBufferStereo = FD3D12DynamicRHI::GetD3DRHI()->IsQuadBufferStereoEnabled();

	FRHITextureCreateDesc CreateDesc = bQuadBufferStereo
		? FRHITextureCreateDesc::Create2DArray(*Name)
		: FRHITextureCreateDesc::Create2D(*Name);

	CreateDesc
		.SetExtent(FIntPoint((uint32)BackBufferDesc.Width, BackBufferDesc.Height))
		.SetFormat(PixelFormat)
		.SetFlags(SwapchainTextureCreateFlags)
		.SetInitialState(ERHIAccess::Present);

	if (bQuadBufferStereo)
	{
		CreateDesc.SetArraySize(2);
	}

	FD3D12DynamicRHI* DynamicRHI = FD3D12DynamicRHI::GetD3DRHI();

	FD3D12Texture* SwapChainTexture = Adapter->CreateLinkedObject<FD3D12Texture>(FRHIGPUMask::All(), [&](FD3D12Device* Device, FD3D12Texture* FirstLinkedObject)
	{
		FD3D12Texture* NewTexture = DynamicRHI->CreateNewD3D12Texture(CreateDesc, Device);

		if (Device->GetGPUIndex() == Parent->GetGPUIndex())
		{
			FD3D12Resource* NewResourceWrapper =
				new FD3D12Resource(
					Device,
					FRHIGPUMask::All(),
					BackBufferResource,
					ED3D12Access::Common,
					BackBufferDesc);
			NewResourceWrapper->AddRef();
			NewTexture->ResourceLocation.AsStandAlone(NewResourceWrapper);
		}
		else // If this is not the GPU which will hold the back buffer, create a compatible texture so that it can still render to the viewport.
		{
			FClearValueBinding ClearValueBinding;
			SafeCreateTexture2D(Device,
				Adapter,
				BackBufferDesc,
				nullptr, // &ClearValueBinding,
				&NewTexture->ResourceLocation,
				NewTexture,
				PixelFormat,
				TexCreate_RenderTargetable | TexCreate_ShaderResource | TexCreate_Presentable,
				ED3D12Access::Common,
				ED3D12Access::Common,
				*Name);
		}

		// active stereoscopy initialization
		if (FD3D12DynamicRHI::GetD3DRHI()->IsQuadBufferStereoEnabled())
		{
			// left
			D3D12_RENDER_TARGET_VIEW_DESC RTVDescLeft = {};
			RTVDescLeft.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
			RTVDescLeft.Format = BackBufferDesc.Format;
			RTVDescLeft.Texture2DArray.MipSlice = 0;
			RTVDescLeft.Texture2DArray.FirstArraySlice = 0;
			RTVDescLeft.Texture2DArray.ArraySize = 1;

			// right
			D3D12_RENDER_TARGET_VIEW_DESC RTVDescRight = {};
			RTVDescRight.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
			RTVDescRight.Format = BackBufferDesc.Format;
			RTVDescRight.Texture2DArray.MipSlice = 0;
			RTVDescRight.Texture2DArray.FirstArraySlice = 1;
			RTVDescRight.Texture2DArray.ArraySize = 1;

			NewTexture->SetNumRTVs(2);
			NewTexture->EmplaceRTV(RTVDescLeft, 0, FirstLinkedObject);
			NewTexture->EmplaceRTV(RTVDescRight, 1, FirstLinkedObject);
		}
		else
		{
			// create the render target view
			D3D12_RENDER_TARGET_VIEW_DESC RTVDesc = {};
			RTVDesc.Format = BackBufferDesc.Format;
			RTVDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
			RTVDesc.Texture2D.MipSlice = 0;

			NewTexture->SetNumRTVs(1);
			NewTexture->EmplaceRTV(RTVDesc, 0, FirstLinkedObject);
		}

		// create a shader resource view to allow using the backbuffer as a texture
		D3D12_SHADER_RESOURCE_VIEW_DESC SRVDesc = {};
		SRVDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		SRVDesc.Format = BackBufferDesc.Format;
		SRVDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		SRVDesc.Texture2D.MostDetailedMip = 0;
		SRVDesc.Texture2D.MipLevels = 1;

		NewTexture->EmplaceSRV(SRVDesc, FirstLinkedObject);

		return NewTexture;
	});

	SetD3D12ResourceName(SwapChainTexture->GetResource(), *Name);

	const D3D12_RESOURCE_ALLOCATION_INFO AllocationInfo = Parent->GetDevice()->GetResourceAllocationInfo(0, 1, &SwapChainTexture->GetResource()->GetDesc());
	SwapChainTexture->ResourceLocation.SetSize(AllocationInfo.SizeInBytes);

	FD3D12TextureStats::D3D12TextureAllocated(*SwapChainTexture);
	return SwapChainTexture;
}

FD3D12Viewport::FD3D12Viewport(class FD3D12Adapter* InParent, const FRHIViewportCreateDesc& CreateDesc)
	: FRHIViewport(CreateDesc)
	, FD3D12AdapterChild(InParent)
	, WindowHandle((HWND)CreateDesc.WindowHandle)
{
}

void FD3D12Viewport::WaitForFrameEventCompletion()
{
	if (FrameSyncPoints.Num())
	{
		for (auto& SyncPoint : FrameSyncPoints)
		{
			if (SyncPoint)
			{
				SyncPoint->Wait();
			}
		}

		FrameSyncPoints.Reset();
	}
}

void FD3D12Viewport::IssueFrameEvent()
{
	TArray<FD3D12Payload*> Payloads;
	for (FD3D12Device* Device : ParentAdapter->GetDevices())
	{
		FD3D12CommandContext& Context = Device->GetDefaultCommandContext();

		FD3D12SyncPointRef SyncPoint = FD3D12SyncPoint::Create(ED3D12SyncPointType::GPUAndCPU, UE_D3D12_STATIC_FNAME("WaitPreviousFrameEvent"));

		Context.SignalSyncPoint(SyncPoint);
		Context.Finalize(Payloads);

		FrameSyncPoints.Emplace(MoveTemp(SyncPoint));
	}

	FD3D12DynamicRHI::GetD3DRHI()->SubmitPayloads(MoveTemp(Payloads));
}

/*==============================================================================
 *	The following RHI functions must be called from the main thread.
 *=============================================================================*/
FViewportRHIRef FD3D12DynamicRHI::RHICreateViewport(const FRHIViewportCreateDesc& CreateDesc)
{
	check(IsInGameThread());

	const uint32 InNumBackBuffers = GD3D12NumViewportBuffers;

	FD3D12Viewport* RenderingViewport = FD3D12Viewport::Create(&GetAdapter(), CreateDesc, InNumBackBuffers);
	RenderingViewport->Init();
	return RenderingViewport;
}

void FD3D12DynamicRHI::RHIReconfigureViewport(FRHIViewport* ViewportRHI, const FRHIViewportDesc& NewDesc)
{
	check(IsInGameThread());
	ResourceCast(ViewportRHI)->Reconfigure(NewDesc);
}

void FD3D12DynamicRHI::RHITick(float DeltaTime)
{
	check(IsInGameThread());

	// Check if any swap chains have been invalidated.
	auto& Viewports = GetAdapter().GetViewports();
	for (int32 ViewportIndex = 0; ViewportIndex < Viewports.Num(); ViewportIndex++)
	{
		Viewports[ViewportIndex]->ConditionalResetSwapChain(false);
	#if UE_TASK_TIMING_ENABLE
		Viewports[ViewportIndex]->UpdateFlipTrackingDisplay(false);
	#endif
	}
}

/*=============================================================================
 *	Viewport functions.
 *=============================================================================*/

void FD3D12DynamicRHI::RHIEndDrawingViewport(FRHICommandListImmediate& RHICmdList, FRHIViewport* ViewportRHI, const FRHIPresentArgsWithStats& PresentArgs)
{
	//
	// Make sure all prior graphics and async compute work has been submitted. This is necessary because D3D12 RHI handles the present from inside the below lambda.
	// Since the present is not yet pipelined via payloads etc, we must ensure prior work has been handed to RHISubmitCommandLists before we translate the lambda.
	//
	// In future, Present() itself should be an enqueued command, and platform RHIs should never implicitly send commands to the GPU queues during RHI translation.
	// All GPU work should be submitted via RHISubmitCommandLists.
	//
	// This is also why there is a task dependency between RHI translate and RHI submission tasks in RHICommandList.cpp.
	// See GRHIGlobals.SupportsConcurrentTranslateAndSubmit
	//
	RHICmdList.ImmediateFlush(EImmediateFlushType::DispatchToRHIThread);

	{
		FRHICommandListScopedPipeline PipelineScope(RHICmdList, ERHIPipeline::Graphics);
		RHICmdList.EnqueueLambda(TEXT("RHIEndDrawingViewport"), [this, ViewportRHI, PresentArgs](FRHICommandListImmediate& ExecutingCmdList)
		{
			FD3D12CommandContextBase& Context = FD3D12CommandContextBase::Get(ExecutingCmdList);

			// Not all platforms have control on the Present Counter, correlate the information FrameCounter -> PresentCounter before Presenting the frame
			RHIFrameInfoSetPresentCounter(PresentArgs.FrameCounter, GRHIPresentCounter);

			FD3D12Viewport* Viewport = FD3D12DynamicRHI::ResourceCast(ViewportRHI);
			SCOPE_CYCLE_COUNTER(STAT_D3D12PresentTime);

		#if !UE_BUILD_SHIPPING
			if (RHIConsoleVariables::LogViewportEvents)
			{
				const FString& ThreadName = FThreadManager::GetThreadName(FPlatformTLS::GetCurrentThreadId());
				UE_LOGF(LogD3D12RHI, Log, "Thread %ls: RHIEndDrawingViewport (Viewport %#016llx: BackBuffer %#016llx: CmdList: %016llx)",
					*ThreadName,
					Viewport,
					Viewport->GetBackBuffer_RHIThread(),
					Context.GetSingleDeviceContext(0)->BaseCommandList().GetNoRefCount()
				);
			}
		#endif

			const bool bNativelyPresented = Viewport->EndRendering(Context, PresentArgs);

			if (bNativelyPresented || PresentArgs.bPresent == false)
			{
				FRenderThreadIdleScope Scope(ERenderThreadIdleTypes::WaitingForAllOtherSleep);
				int32 FinishCurrentFrame = UE::FramePacing::ReadCvarWithOverride(UE::FramePacing::EPacingCvar::FinishCurrentFrame);

				if (FinishCurrentFrame == 0)
				{
					// Wait for the GPU to finish rendering the previous frame before finishing this frame.
					Viewport->WaitForFrameEventCompletion();
					Viewport->IssueFrameEvent();
				}
				else if (FinishCurrentFrame > 0)
				{
					// Finish current frame immediately to reduce latency
					Viewport->IssueFrameEvent();
					Viewport->WaitForFrameEventCompletion();
				}
				else if (FinishCurrentFrame < 0)
				{
					//No frame wait
				}
			}
		});
	}

#if !UE_BUILD_SHIPPING
	if (RHIConsoleVariables::LogViewportEvents)
	{
		const FString& ThreadName = FThreadManager::GetThreadName(FPlatformTLS::GetCurrentThreadId());
		UE_LOGF(LogD3D12RHI, Log, "Thread %ls: RHIEndDrawingViewport", *ThreadName);
	}
#endif

	// Don't need to do anything on the back because dummy back buffer texture is used to make sure the correct back
	// buffer index is always used on RHI thread

	// But advance the expected present GPU index so the next call to RHIGetViewportNextPresentGPUIndex returns the expected GPU index for the next present.
	// Warning: when present fails or is not called on the RHIThread then this might not be in sync but RHI thread will fix up the correct state
	//          Present doesn't happen so shouldn't matter that the index was wrong then
	ResourceCast(ViewportRHI)->AdvanceExpectedBackBufferIndex_RenderThread(PresentArgs.bPresent);
}

uint32 FD3D12DynamicRHI::RHIGetViewportNextPresentGPUIndex(FRHIViewport* ViewportRHI)
{
	check(IsInRenderingThread());
	
#if WITH_MGPU	
	const FD3D12Viewport* Viewport = FD3D12DynamicRHI::ResourceCast(ViewportRHI);
	if (Viewport)
	{
		return Viewport->GetNextPresentGPUIndex();
	}
#endif // WITH_MGPU

	return 0;
}

FTextureRHIRef FD3D12DynamicRHI::RHIGetViewportBackBuffer(FRHIViewport* ViewportRHI)
{
	check(IsInRenderingThread());

	const FD3D12Viewport* const Viewport = FD3D12DynamicRHI::ResourceCast(ViewportRHI);

	FRHITexture* SelectedBackBuffer = Viewport->GetBackBuffer_RenderThread();
#if !UE_BUILD_SHIPPING
	if (RHIConsoleVariables::LogViewportEvents)
	{
		const FString& ThreadName = FThreadManager::GetThreadName(FPlatformTLS::GetCurrentThreadId());
		UE_LOGF(LogD3D12RHI, Log, "Thread %ls: RHIGetViewportBackBuffer (Viewport %#016llx: BackBuffer %#016llx)", *ThreadName, Viewport, SelectedBackBuffer);
	}
#endif

	return SelectedBackBuffer;
}

void FD3D12Viewport::SyncToSubmissionThread(FD3D12CommandContextBase& ContextBase)
{
	// Sync with the submission thread 
	for (uint32 GPUIndex : FRHIGPUMask::All())
	{
		FD3D12CommandContext& Context = *ContextBase.GetSingleDeviceContext(GPUIndex);

		// Currently, the swap chain Present() is called directly by the RHI thread.
		// We need to submit the above commands and wait for the submission thread to process everything before we can continue.
		Context.FlushCommands(ED3D12FlushFlags::WaitForSubmission);
	}
}
