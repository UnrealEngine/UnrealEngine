// Copyright Epic Games, Inc. All Rights Reserved.

#include "WebGPURHI.h"
#include "WebGPUPlatform.h"
#include "Math/UnrealMath.h"

// The surface is configured at the requested size, and the back buffer textures handed out are always BGRA8
// (whatever format the surface itself uses). The canvas has no fullscreen state and no HDR output.
static FRHIViewportDesc GetAppliedViewportDesc(FIntPoint Size)
{
	return FRHIViewportDesc(Size, PF_B8G8R8A8, false, FRHIViewportHDRDesc());
}

FWebGPUViewport::FWebGPUViewport(const char* InCanvasName, const FRHIViewportCreateDesc& CreateDesc)
	: FRHIViewport(CreateDesc)
	, CanvasName(InCanvasName)
{
	Surface = FWebGPUPlatform::CreateSurface(WebGPUGlobals.Instance, CreateDesc.WindowHandle, StringCast<TCHAR>(InCanvasName).Get());
	
	ENQUEUE_RENDER_COMMAND(FWebGPUViewport)(
		[this, SizeX = CreateDesc.Size.X, SizeY = CreateDesc.Size.Y](FRHICommandListImmediate& RHICmdList)
		{
			Resize(SizeX, SizeY, false);
		});

	// The applied desc doesn't depend on the render-thread resize above, so it can be stored straight away.
	UpdateViewportDesc(GetAppliedViewportDesc(CreateDesc.Size));
}

FWebGPUViewport::~FWebGPUViewport()
{
}

FWebGPUTexture* FWebGPUViewport::FindOrCreateViewportTexture()
{
	int Index = WebGPUGlobals.FrameNum & 1;

	wgpu::SurfaceTexture CurrentBackBuffer = {};
	Surface.GetCurrentTexture(&CurrentBackBuffer);
	wgpu::Texture SurfaceBuffer = CurrentBackBuffer.texture;

	if (BackBuffers[Index] == nullptr)
	{
		FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(TEXT("WebGPUBackBuffer"), SurfaceBuffer.GetWidth(), SurfaceBuffer.GetHeight(), PF_B8G8R8A8)
			.SetClearValue(FClearValueBinding::None)
			.SetFlags(ETextureCreateFlags::RenderTargetable);
		Desc.SetInitialState(RHIGetDefaultResourceState(Desc.Flags, false));

		BackBuffers[Index] = new FWebGPUTexture(Desc);
	}

	BackBuffers[Index]->Texture = SurfaceBuffer;
	BackBuffers[Index]->TextureView = SurfaceBuffer.CreateView();
	return BackBuffers[Index];
}

void FWebGPUViewport::Resize(int SizeX, int SizeY, bool bIsFullscreen)
{
	if (SizeX == WebGPUGlobals.BackBufferSizeX && SizeY == WebGPUGlobals.BackBufferSizeY)
	{
		return;
	}

	
#if ENABLE_WEBGPU_DEVTOOLS
	{
		wgpu::TextureDescriptor descriptor{};
		descriptor.usage = wgpu::TextureUsage::RenderAttachment;
		descriptor.size = { SizeX, SizeY, 1 };
		descriptor.format = wgpu::TextureFormat::BGRA8Unorm;
		OffscreenColorTexture = WebGPUGlobals.Device.CreateTexture(&descriptor);
		OffscreenColorView = OffscreenColorTexture.CreateView();
	}
#else
	wgpu::SurfaceCapabilities Capabilities;
	Surface.GetCapabilities(WebGPUGlobals.Adapter, &Capabilities);
	auto Format = Capabilities.formats[0];

	wgpu::SurfaceConfiguration Config
	{ 
		.device			= WebGPUGlobals.Device,
		.format			= Format,
		.width			= (uint32)SizeX,
		.height			= (uint32)SizeY,
		.presentMode	= wgpu::PresentMode::Fifo 
	};

	Surface.Configure(&Config);
#endif
	{
		wgpu::TextureDescriptor descriptor{};
		descriptor.usage = wgpu::TextureUsage::RenderAttachment;
		descriptor.size = { (uint32)SizeX, (uint32)SizeY, 1 };
		descriptor.format = wgpu::TextureFormat::Depth32Float;
		CanvasDepthStencilView = WebGPUGlobals.Device.CreateTexture(&descriptor).CreateView();
	}

	WebGPUGlobals.BackBufferSizeX = SizeX;
	WebGPUGlobals.BackBufferSizeY = SizeY;

	for (int Index = 0; Index < UE_ARRAY_COUNT(BackBuffers); Index++)
	{
		BackBuffers[Index] = nullptr;
	}
}

void FWebGPUViewport::Reconfigure(const FRHIViewportDesc& NewDesc)
{
	Resize(NewDesc.Size.X, NewDesc.Size.Y, NewDesc.bFullScreen);
	UpdateViewportDesc(GetAppliedViewportDesc(NewDesc.Size));
}

void FWebGPUViewport::End(wgpu::CommandEncoder& Encoder, bool bPresent)
{
	//Pass.End();

	if (bPresent)
	{
		Surface.Present();
	}

//Pass = nullptr;
}

FViewportRHIRef FWebGPURHI::RHICreateViewport(const FRHIViewportCreateDesc& CreateDesc)
{
	printf("CREATING VIEWPORT: %p / %ux%u, pixelfmt: %u\n", CreateDesc.WindowHandle, (uint32)CreateDesc.Size.X, (uint32)CreateDesc.Size.Y, (uint32)CreateDesc.PixelFormat);
	return new FWebGPUViewport("#canvas", CreateDesc);
}

void FWebGPURHI::RHIReconfigureViewport(FRHIViewport* ViewportRHI, const FRHIViewportDesc& NewDesc)
{
	printf("RESIZING VIEWPORT: %ux%u\n", (uint32)NewDesc.Size.X, (uint32)NewDesc.Size.Y);
	ResourceCast(ViewportRHI)->Reconfigure(NewDesc);

	WebGPUGlobals.BackBufferSizeX = NewDesc.Size.X;
	WebGPUGlobals.BackBufferSizeY = NewDesc.Size.Y;
}

void FWebGPURHI::RHIEndDrawingViewport(FRHICommandListImmediate& RHICmdList, FRHIViewport* ViewportRHI, const FRHIPresentArgsWithStats& PresentArgs)
{
	//
	// Since WebGPU RHI does not implement parallel translation, we can enqueue the present from within an RHI command lambda.
	// This will run after all prior work that has already been recorded by the renderer, on the RHI thread.
	//
	RHICmdList.EnqueueLambda(TEXT("RHIEndDrawingViewport"), [this, ViewportRHI, PresentArgs](FRHICommandListImmediate&)
	{
//		printf("[%d] RHIEndDrawingViewport\n", WebGPUGlobals.FrameNum);

		FWebGPUViewport* Viewport = ResourceCast(ViewportRHI);
		Viewport->End(Encoder, bPresent);

		wgpu::CommandBuffer commands;
		commands = Encoder.Finish();
		WebGPUGlobals.Queue.Submit(1, &commands);

		if (QueryResultsBuffer)
		{
			printf("game thread ID: %u\n", FPlatformTLS::GetCurrentThreadId());

			void* UserData = nullptr;

			const auto OnBufferMapped = [](wgpu::MapAsyncStatus Status, wgpu::StringView Message, void* UserData) -> void
			{
				printf("mapped callback thread ID: %u\n", FPlatformTLS::GetCurrentThreadId());
				UE_FORCE_CRASH();
			};

			QueryResultsBuffer.MapAsync(
				wgpu::MapMode::Read, 
				0, 
				WGPU_WHOLE_MAP_SIZE, 
				wgpu::CallbackMode::AllowProcessEvents, 
				OnBufferMapped, 
				UserData
			);
		
			QueryResultsBuffer = nullptr;
			QueryResolveBuffer = nullptr;
		}
	
		// start a new encoder
		Encoder = WebGPUGlobals.Device.CreateCommandEncoder();
	});
}

FTextureRHIRef FWebGPURHI::RHIGetViewportBackBuffer(FRHIViewport* ViewportRHI)
{
//	printf("[%d]   RHIGetViewportBackBuffer\n", WebGPUGlobals.FrameNum);
	FWebGPUViewport* Viewport = ResourceCast(ViewportRHI);
	return Viewport->FindOrCreateViewportTexture();
	
	//FRHITextureCreateDesc Desc =
	//	FRHITextureCreateDesc::Create2D(TEXT("WebGPUBackBuffer"), 1, 1, PF_B8G8R8A8)
	//	.SetClearValue(FClearValueBinding::None)
	//	.SetFlags(ETextureCreateFlags::RenderTargetable);
	//
	//Desc.SetInitialState(RHIGetDefaultResourceState(Desc.Flags, false));

	//return new FWebGPUTexture(Desc);
}

void FWebGPURHI::RHISetViewport(float MinX, float MinY, float MinZ, float MaxX, float MaxY, float MaxZ)
{
//	printf("[%d]   RHISetViewport\n", WebGPUGlobals.FrameNum);
	//WebGPUGlobals.VPMinX = MinX;
	//WebGPUGlobals.VPMinY = MinY;
	//WebGPUGlobals.VPMinZ = MinZ;
	//WebGPUGlobals.VPWidth = MaxX - MinX;
	//WebGPUGlobals.VPHeight = MaxY - MinY;
	//WebGPUGlobals.VPMaxZ = MaxZ;

//	Pass.SetViewport(MinX, MinY, MaxX - MinX, MaxY - MinY, MinZ, MaxZ);
}

void FWebGPURHI::RHISetScissorRect(bool bEnable, uint32 MinX, uint32 MinY, uint32 MaxX, uint32 MaxY)
{
	//if (bEnable)
	//{
	//	Pass.SetScissorRect(MinX, MinY, MaxX - MinX, MaxY - MinY);
	//}
	//else
	//{
	//	Pass.SetScissorRect(0, 0, WebGPUGlobals.BackBufferSizeX, WebGPUGlobals.BackBufferSizeY);
	//}


	//if (bEnable)
	//{
	//	WebGPUGlobals.ScMinX = MinX;
	//	WebGPUGlobals.ScMinY = MinY;
	//	WebGPUGlobals.ScWidth = MaxX - MinX;
	//	WebGPUGlobals.ScHeight = MaxY - MinY;
	//}
	//else
	//{
	//	WebGPUGlobals.ScMinX = 0;
	//	WebGPUGlobals.ScMinY = 0;
	//	WebGPUGlobals.ScWidth = 0xFFFFFFFF;
	//	WebGPUGlobals.ScHeight = 0xFFFFFFFF;
	//}
}

wgpu::LoadOp TranslateLoadOp(ERenderTargetActions Actions)
{
	switch (GetLoadAction(Actions))
	{
		case ERenderTargetLoadAction::EClear:	return wgpu::LoadOp::Clear;
			
		case ERenderTargetLoadAction::ELoad:
		case ERenderTargetLoadAction::ENoAction:
		default:		return wgpu::LoadOp::Load;
	};
}

wgpu::StoreOp TranslateStoreOp(ERenderTargetActions Actions)
{
	switch (GetStoreAction(Actions))
	{
		case ERenderTargetStoreAction::EStore:
		case ERenderTargetStoreAction::EMultisampleResolve:	return wgpu::StoreOp::Store;

		case ERenderTargetStoreAction::ENoAction:
		default:		return wgpu::StoreOp::Discard;
	};
}

void FWebGPURHI::RHIBeginRenderPass(const FRHIRenderPassInfo& Info, const TCHAR* InName)
{
//	printf("[%d] RHIBeginRenderPass\n", WebGPUGlobals.FrameNum);

	CurrentRPInfo = Info;

	wgpu::RenderPassDescriptor renderPassDesc = {};
	wgpu::RenderPassColorAttachment attachment{};
	wgpu::RenderPassDepthStencilAttachment depthStencilAttachment{};

	FWebGPUTexture* Color = ResourceCast(Info.ColorRenderTargets[0].RenderTarget);
	if (Color)
	{
		const FClearValueBinding& ClearValue = Color->GetClearBinding();
		if (ClearValue.ColorBinding == EClearBinding::EColorBound)
		{
			const FLinearColor& ClearColor = ClearValue.GetClearColor();
			attachment.clearValue = { ClearColor.R, ClearColor.G, ClearColor.B, ClearColor.A };
		}

		attachment.view = Color->TextureView;
		attachment.loadOp = TranslateLoadOp(Info.ColorRenderTargets[0].Action);
		attachment.storeOp = TranslateStoreOp(Info.ColorRenderTargets[0].Action);
		renderPassDesc.colorAttachmentCount = 1;
		renderPassDesc.colorAttachments = &attachment;
	}

	FWebGPUTexture* Depth = ResourceCast(Info.DepthStencilRenderTarget.DepthStencilTarget);
	if (Depth && Depth->bIsDepthStencil)
	{
		float DepthClearValue = 0.0f;
		uint32 StencilClearValue = 0;
		const FClearValueBinding& ClearValue = Depth->GetClearBinding();
		if (ClearValue.ColorBinding == EClearBinding::EDepthStencilBound)
		{
			ClearValue.GetDepthStencil(DepthClearValue, StencilClearValue);
		}
//		else if(!ArrayTargets && ArrayRenderLayers > 1)
//		{
//			DepthClearValue = 1.0f;
//		}

		depthStencilAttachment.view = Depth->TextureView;
		depthStencilAttachment.depthClearValue = DepthClearValue;
		depthStencilAttachment.depthLoadOp = TranslateLoadOp(GetDepthActions(Info.DepthStencilRenderTarget.Action));
		depthStencilAttachment.depthStoreOp = TranslateStoreOp(GetDepthActions(Info.DepthStencilRenderTarget.Action));
		if (Depth->bHasStencil)
		{
			depthStencilAttachment.stencilClearValue = StencilClearValue;
			depthStencilAttachment.stencilLoadOp = TranslateLoadOp(GetStencilActions(Info.DepthStencilRenderTarget.Action));
			depthStencilAttachment.stencilStoreOp = TranslateStoreOp(GetStencilActions(Info.DepthStencilRenderTarget.Action));
		}
		renderPassDesc.depthStencilAttachment = &depthStencilAttachment;
	}
//	uint32 NumOcclusionQueries = 0;
//	bool bOcclusionQueries = false;
	
	if (Info.bOcclusionQueries || Info.NumOcclusionQueries > 0)
	{
//		printf("[%d] Starting Pass %s, OcclsuionQueries: %d / %d\n", WebGPUGlobals.FrameNum, TCHAR_TO_ANSI(InName), Info.bOcclusionQueries, Info.NumOcclusionQueries);
		
		check(QueryResolveBuffer == nullptr);
		
		wgpu::QuerySetDescriptor QueryDesc{};
		QueryDesc.type = wgpu::QueryType::Occlusion;
		QueryDesc.count = Info.NumOcclusionQueries;
		
		CurrentQuerySet = WebGPUGlobals.Device.CreateQuerySet(&QueryDesc);
		NextQueryIndex = 0;
		
		renderPassDesc.occlusionQuerySet = CurrentQuerySet;

		wgpu::BufferDescriptor Desc;
		Desc.usage = wgpu::BufferUsage::QueryResolve | wgpu::BufferUsage::CopySrc;
		Desc.size = CurrentRPInfo.NumOcclusionQueries * 8; // each query is 8 bytes
		
		QueryResolveBuffer = WebGPUGlobals.Device.CreateBuffer(&Desc);
		
		Desc.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
		QueryResultsBuffer = WebGPUGlobals.Device.CreateBuffer(&Desc);

		// immediately enqueue for deletion later on (
		// @todo: reuese, but we will need to grow, and maybe handle multiple per frame
		WebGPUGlobals.BuffersToDelete[WebGPUGlobals.FrameNum & 3].Add(QueryResolveBuffer);
		WebGPUGlobals.BuffersToDelete[WebGPUGlobals.FrameNum & 3].Add(QueryResultsBuffer);
	}
	
	renderPassDesc.label = "RHIBeginRenderPass";

	Pass = Encoder.BeginRenderPass(&renderPassDesc);
	Pass.SetLabel("RHIBeginRenderPass::Pass");
}

void FWebGPURHI::RHIEndRenderPass()
{
//	printf("[%d] RHIEndRenderPass\n", WebGPUGlobals.FrameNum);

	Pass.End();
	Pass = nullptr;

	if (CurrentQuerySet != nullptr)
	{
		Encoder.ResolveQuerySet(CurrentQuerySet, 0, NextQueryIndex, QueryResolveBuffer, 0);
		Encoder.CopyBufferToBuffer(QueryResolveBuffer, 0, QueryResultsBuffer, 0, NextQueryIndex * 8);
		
		CurrentQuerySet = nullptr;
	}
}
