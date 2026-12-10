// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WebRHIViewport.h"

FWebGpuViewport::~FWebGpuViewport()
{
	ReleaseBackTexture();
	if (Surface)
	{
		wgpuSurfaceUnconfigure(Surface);
		wgpuSurfaceRelease(Surface);
	}
}

void FWebGpuViewport::ConfigureSurface()
{
	checkf(SizeX <= Device->Limits.maxTextureDimension2D && SizeY <= Device->Limits.maxTextureDimension2D, TEXT("WebRHI: viewport %ux%u exceeds the device's largest 2D texture (%u)"), SizeX, SizeY, Device->Limits.maxTextureDimension2D);
	WGPUSurfaceConfiguration Configuration = WGPU_SURFACE_CONFIGURATION_INIT;
	Configuration.device = Device->Device;
	Configuration.format = Format;
	Configuration.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopyDst;
	Configuration.width = FMath::Max(SizeX, 1u);
	Configuration.height = FMath::Max(SizeY, 1u);
	Configuration.presentMode = PresentMode;
	wgpuSurfaceConfigure(Surface, &Configuration);
}

void FWebGpuViewport::Configure()
{
	ConfigureSurface();
	ReleaseBackTexture();
	WGPUTextureDescriptor Desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
	Desc.label = { "WebRHIBackBuffer", WGPU_STRLEN };
	Desc.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc | WGPUTextureUsage_CopyDst | WGPUTextureUsage_TextureBinding;
	Desc.size = { FMath::Max(SizeX, 1u), FMath::Max(SizeY, 1u), 1 };
	Desc.format = Format;
	BackTexture = wgpuDeviceCreateTexture(Device->Device, &Desc);
	BackView = wgpuTextureCreateView(BackTexture, nullptr);
}

bool FWebGpuViewport::EncodePresent(WGPUCommandEncoder Encoder, bool bIsLockedToVsync, WGPUSurfaceTexture& OutSurfaceTexture)
{
	const uint64 Start = FPlatformTime::Cycles64();
	const WGPUPresentMode RequestedPresentMode = bIsLockedToVsync ? WGPUPresentMode_Fifo : UnlockedPresentMode;
	if (RequestedPresentMode != PresentMode)
	{
		PresentMode = RequestedPresentMode;
		ConfigureSurface();
	}

	wgpuSurfaceGetCurrentTexture(Surface, &OutSurfaceTexture);
	const bool bNeedsReconfigure = OutSurfaceTexture.status == WGPUSurfaceGetCurrentTextureStatus_Outdated || OutSurfaceTexture.status == WGPUSurfaceGetCurrentTextureStatus_Lost;
	if (bNeedsReconfigure)
	{
		ConfigureSurface();
		wgpuSurfaceGetCurrentTexture(Surface, &OutSurfaceTexture);
	}

	UE::WebRHI::GSurfaceAcquireCycles += FPlatformTime::Cycles64() - Start;
	if (OutSurfaceTexture.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal && OutSurfaceTexture.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal)
	{
		UE_LOGF(LogWebRHI, Error, "Surface texture unavailable (status %d); the frame is not presented", int32(OutSurfaceTexture.status));
		return false;
	}

	WGPUTexelCopyTextureInfo Source = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
	Source.texture = BackTexture;
	WGPUTexelCopyTextureInfo Dest = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
	Dest.texture = OutSurfaceTexture.texture;
	const WGPUExtent3D Extent = { FMath::Min(SizeX, wgpuTextureGetWidth(OutSurfaceTexture.texture)), FMath::Min(SizeY, wgpuTextureGetHeight(OutSurfaceTexture.texture)), 1 };
	wgpuCommandEncoderCopyTextureToTexture(Encoder, &Source, &Dest, &Extent);
	return true;
}

void FWebGpuViewport::FinishPresent(WGPUSurfaceTexture& SurfaceTexture)
{
	UE::WebRHI::PresentSurface(Surface);
	wgpuTextureRelease(SurfaceTexture.texture);
	SurfaceTexture.texture = nullptr;
}

void FWebGpuViewport::ReleaseBackTexture()
{
	if (BackView)
	{
		wgpuTextureViewRelease(BackView);
		BackView = nullptr;
	}
	if (BackTexture)
	{
		wgpuTextureRelease(BackTexture);
		BackTexture = nullptr;
	}
}

FWebRHIViewport::FWebRHIViewport(const FWebRHIDevice& InDevice, const FRHIViewportCreateDesc& CreateDesc)
	: FRHIViewport(CreateDesc)
	, SizeX(uint32(CreateDesc.Size.X))
	, SizeY(uint32(CreateDesc.Size.Y))
{
	void* WindowHandle = CreateDesc.WindowHandle;
	Gpu = new FWebGpuViewport();
	Gpu->Device = &InDevice;
	Gpu->SizeX = SizeX;
	Gpu->SizeY = SizeY;
	UE::WebRHI::GetExecutor().EnqueueAndWait([this, WindowHandle]()
	{
		Gpu->Surface = UE::WebRHI::CreateSurface(Gpu->Device->Instance, WindowHandle);
		checkf(Gpu->Surface, TEXT("WebRHI: surface creation failed"));

		WGPUSurfaceCapabilities Capabilities = WGPU_SURFACE_CAPABILITIES_INIT;
		const WGPUStatus CapabilitiesStatus = wgpuSurfaceGetCapabilities(Gpu->Surface, Gpu->Device->Adapter, &Capabilities);
		if (CapabilitiesStatus != WGPUStatus_Success || Capabilities.formatCount == 0)
		{
			UE_LOGF(LogWebRHI, Fatal, "WebRHI: the surface reports no formats (capabilities status %d)", int32(CapabilitiesStatus));
		}

		Gpu->Format = Capabilities.formats[0];
		const TConstArrayView<WGPUPresentMode> PresentModes(Capabilities.presentModes, int32(Capabilities.presentModeCount));
		if (PresentModes.Contains(WGPUPresentMode_Immediate))
		{
			Gpu->UnlockedPresentMode = WGPUPresentMode_Immediate;
		}
		else if (PresentModes.Contains(WGPUPresentMode_Mailbox))
		{
			Gpu->UnlockedPresentMode = WGPUPresentMode_Mailbox;
		}

#if WITH_WEBGPU_DAWN_NATIVE
		checkf((Capabilities.usages & WGPUTextureUsage_CopyDst) != 0, TEXT("WebRHI: the surface does not support copy-destination usage, which presenting the back buffer needs"));
#endif
		wgpuSurfaceCapabilitiesFreeMembers(Capabilities);
		Gpu->Configure();
	});

	switch (Gpu->Format)
	{
	case WGPUTextureFormat_BGRA8Unorm:
		PixelFormat = PF_B8G8R8A8;
		break;
	case WGPUTextureFormat_RGBA8Unorm:
		PixelFormat = PF_R8G8B8A8;
		break;
	case WGPUTextureFormat_RGBA16Float:
		PixelFormat = PF_FloatRGBA;
		break;
	default:
		UE_LOGF(LogWebRHI, Fatal, "The surface's preferred format %d has no pixel format", int32(Gpu->Format));
	}

	FRHIViewportDesc ActualDesc = CreateDesc;
	ActualDesc.PixelFormat = PixelFormat;
	ActualDesc.HDR = FRHIViewportHDRDesc();
	UpdateViewportDesc(ActualDesc);

	CreateBackBuffer();
}

FWebRHIViewport::~FWebRHIViewport()
{
	BackBuffer = nullptr;
	UE::WebRHI::GetExecutor().Enqueue([Viewport = MoveTemp(Gpu)]() {});
}

void FWebRHIViewport::CreateBackBuffer()
{
	const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(TEXT("WebRHIBackBuffer"), int32(SizeX), int32(SizeY), PixelFormat)
		.SetFlags(ETextureCreateFlags::RenderTargetable | ETextureCreateFlags::Presentable)
		.SetClearValue(ClearValue)
		.SetInitialState(ERHIAccess::Present);
	BackBuffer = new FWebRHITexture(Desc, Gpu);
}

void FWebRHIViewport::SetClearColor(const FLinearColor& Color)
{
	ClearValue = FClearValueBinding(Color);
	CreateBackBuffer();
}

void FWebRHIViewport::Reconfigure(const FRHIViewportDesc& NewDesc)
{
	FRHIViewportDesc ActualDesc = NewDesc;
	ActualDesc.PixelFormat = PixelFormat;
	ActualDesc.HDR = FRHIViewportHDRDesc();
	UpdateViewportDesc(ActualDesc);

	const uint32 InSizeX = uint32(NewDesc.Size.X);
	const uint32 InSizeY = uint32(NewDesc.Size.Y);
	SizeX = InSizeX;
	SizeY = InSizeY;
	UE::WebRHI::GetExecutor().Enqueue([Gpu = Gpu, InSizeX, InSizeY]()
	{
		Gpu->SizeX = InSizeX;
		Gpu->SizeY = InSizeY;
		Gpu->Configure();
	});
	CreateBackBuffer();
}
