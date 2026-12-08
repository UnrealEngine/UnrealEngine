// Copyright Epic Games, Inc. All Rights Reserved.

#include "WebGPURHI.h"
#include "Misc/CoreMisc.h"
#include "Misc/DelayedAutoRegister.h"
#include "Containers/List.h"
#include "RenderResource.h"
#include "RenderUtils.h"
#include "RHICommandList.h"
#include "DataDrivenShaderPlatformInfo.h"

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#endif
//#include <emscripten/html5.h>
//#include <emscripten/html5_webgpu.h>

#include <webgpu/webgpu_cpp.h>

#if PLATFORM_WINDOWS
#pragma comment(lib, "mincore")
#endif

FWebGPUGlobals WebGPUGlobals{  };

const uint32_t kWidth = 300;
const uint32_t kHeight = 150;

static bool bIsWgpuInitialized = false;

#define INIT_MODE 1
#if INIT_MODE == 0
FDelayedAutoRegisterHelper GInitDevice(EDelayedRegisterRunPhase::StartOfEnginePreInit, []
#elif INIT_MODE == 1
void InitDevice(void (*callback)())
#elif INIT_MODE == 2
struct FMainThreadInit
{
	FMainThreadInit()
#endif
	{
//		wgpu::InstanceDescriptor Desc{};
		WebGPUGlobals.Instance = wgpu::CreateInstance(nullptr);
		
		printf("Kicking off WebGPU!\n");
		WebGPUGlobals.Instance.RequestAdapter(nullptr, wgpu::CallbackMode::AllowSpontaneous,
			[](wgpu::RequestAdapterStatus status, wgpu::Adapter Adapter, wgpu::StringView Message, void* userdata) -> void
			{
				if (Message.data)
				{
					printf("RequestAdapter: %s\n", Message.data);
				}

				if (status == wgpu::RequestAdapterStatus::Unavailable)
				{
					printf("WebGPU unavailable; exiting cleanly\n");
					// exit(0) (rather than emscripten_force_exit(0)) ensures there is
					// no dangling keepalive.
#if (defined(_REENTRANT) && _REENTRANT)
					// FIXME: In multi-threaded builds this callback runs on the main
					// which seems to be causing the runtime to stay alive here and
					// results in the 99 being returned.
					emscripten_force_exit(0);
#else
					exit(0);
#endif
				}

				check(status == wgpu::RequestAdapterStatus::Success);

				printf("WebGPU available!\n");

				wgpu::Limits Limits{};
				//Limits.maxVertexBuffers = 16;

				static wgpu::FeatureName Features[]
				{
					wgpu::FeatureName::TextureCompressionBC,
					wgpu::FeatureName::TimestampQuery,
					wgpu::FeatureName::ShaderF16,
					wgpu::FeatureName::RG11B10UfloatRenderable,
				};

				wgpu::DeviceDescriptor DeviceDesc;
				DeviceDesc.requiredFeatureCount = UE_ARRAY_COUNT(Features);
				DeviceDesc.requiredFeatures = Features;
				DeviceDesc.requiredLimits = &Limits;

				WebGPUGlobals.Adapter = Adapter;

				Adapter.RequestDevice(&DeviceDesc, wgpu::CallbackMode::AllowSpontaneous,
				[](wgpu::RequestDeviceStatus status, wgpu::Device Device, wgpu::StringView Message, void* UserData) -> void
				{
					if (Message.data)
					{
						printf("RequestDevice: %s\n", Message.data);
					}

					check(status == wgpu::RequestDeviceStatus::Success);

					WebGPUGlobals.Device = Device;
					bIsWgpuInitialized = true;
					reinterpret_cast<void (*)()>(UserData)();
				}, userdata);
			},
			reinterpret_cast<void*>(callback));
	}
#if INIT_MODE == 0
	);
#elif INIT_MODE == 1

#elif INIT_MODE == 2
} GMainThreadInit;
#endif


FWebGPURHI::FWebGPURHI()
{
	using namespace wgpu;
	
	StaticUniformBuffers.AddZeroed(FUniformBufferStaticSlotRegistry::Get().GetSlotCount());

	wgpu::Limits SupportedLimits;
	WebGPUGlobals.Device.GetLimits(&SupportedLimits);
	wgpu::Limits& Limits = SupportedLimits;

	GMaxRHIShaderPlatform = ShaderFormatToLegacyShaderPlatform("SF_WEBGPU_MOBILE");
	GMaxTextureDimensions = Limits.maxTextureDimension2D;
	GMaxTextureMipCount = FPlatformMath::CeilLogTwo(GMaxTextureDimensions) + 1;
	GMaxTextureMipCount = FPlatformMath::Min<int32>( MAX_TEXTURE_MIP_COUNT, GMaxTextureMipCount );
	GRHIMaxDispatchThreadGroupsPerDimension.X =
		GRHIMaxDispatchThreadGroupsPerDimension.Y =
		GRHIMaxDispatchThreadGroupsPerDimension.Z = Limits.maxComputeWorkgroupsPerDimension;

	GRHIGlobals.MaxViewSizeBytesForNonTypedBuffer = 1 << 27;
	GRHIGlobals.MaxViewDimensionForTypedBuffer = 1 << 27;
	GRHIGlobals.MaxComputeStorageBuffers = int32(FMath::Min<uint32>(Limits.maxStorageBuffersPerShaderStage, MAX_int32));

	GRHISupportsTextureStreaming = false;
	
	GPixelFormats[PF_Unknown		].PlatformFormat = (uint32)TextureFormat::Undefined;
	GPixelFormats[PF_A32B32G32R32F	].PlatformFormat = (uint32)TextureFormat::RGBA32Float;
	GPixelFormats[PF_B8G8R8A8		].PlatformFormat = (uint32)TextureFormat::RGBA8Unorm;
	GPixelFormats[PF_G8				].PlatformFormat = (uint32)TextureFormat::R8Unorm;
	GPixelFormats[PF_G16			].PlatformFormat = (uint32)TextureFormat::R16Float;
	GPixelFormats[PF_DXT1			].PlatformFormat = (uint32)TextureFormat::BC1RGBAUnorm;
	GPixelFormats[PF_DXT3			].PlatformFormat = (uint32)TextureFormat::BC2RGBAUnorm;
	GPixelFormats[PF_DXT5			].PlatformFormat = (uint32)TextureFormat::BC3RGBAUnorm;
	GPixelFormats[PF_BC4			].PlatformFormat = (uint32)TextureFormat::BC4RUnorm;
	GPixelFormats[PF_UYVY			].PlatformFormat = (uint32)TextureFormat::Undefined;		// TODO: Not supported?
	GPixelFormats[PF_DepthStencil	].PlatformFormat = (uint32)TextureFormat::Depth24PlusStencil8;
	GPixelFormats[PF_DepthStencil	].BlockBytes = 4;
	GPixelFormats[PF_DepthStencil	].Supported = true;
	GPixelFormats[PF_DepthStencil	].bIs24BitUnormDepthStencil = true;
//	GPixelFormats[PF_X24_G8			].PlatformFormat = DXGI_FORMAT_X24_TYPELESS_G8_UINT;
//	GPixelFormats[PF_X24_G8			].BlockBytes = 4;
//	GPixelFormats[PF_X24_G8			].Supported = true;
	GPixelFormats[PF_ShadowDepth	].PlatformFormat = (uint32)TextureFormat::Depth16Unorm; // maybe Depth32F?
	GPixelFormats[PF_ShadowDepth	].BlockBytes = 2;
	GPixelFormats[PF_ShadowDepth	].Supported = true;
	GPixelFormats[PF_R32_FLOAT		].PlatformFormat = (uint32)TextureFormat::R32Float;
	GPixelFormats[PF_G16R16			].PlatformFormat = (uint32)TextureFormat::RG16Float; // D3D has Unorm here
	GPixelFormats[PF_G16R16F		].PlatformFormat = (uint32)TextureFormat::RG16Float;
	GPixelFormats[PF_G16R16F_FILTER	].PlatformFormat = (uint32)TextureFormat::RG16Float;
	GPixelFormats[PF_G32R32F		].PlatformFormat = (uint32)TextureFormat::RG32Float;
	GPixelFormats[PF_A2B10G10R10	].PlatformFormat = (uint32)TextureFormat::RGB10A2Unorm;
	GPixelFormats[PF_A16B16G16R16	].PlatformFormat = (uint32)TextureFormat::RGBA16Float; // D3D had unorm
	GPixelFormats[PF_D24			].PlatformFormat = (uint32)TextureFormat::Depth24Plus;
	GPixelFormats[PF_R16F			].PlatformFormat = (uint32)TextureFormat::R16Float;
	GPixelFormats[PF_R16F_FILTER	].PlatformFormat = (uint32)TextureFormat::R16Float;

	GPixelFormats[PF_FloatRGB		].PlatformFormat = (uint32)TextureFormat::RG11B10Ufloat;
	GPixelFormats[PF_FloatRGB		].BlockBytes = 4;
	GPixelFormats[PF_FloatRGBA		].PlatformFormat = (uint32)TextureFormat::RGBA16Float;
	GPixelFormats[PF_FloatRGBA		].BlockBytes = 8;
	GPixelFormats[PF_FloatR11G11B10	].PlatformFormat = (uint32)TextureFormat::RG11B10Ufloat;
	GPixelFormats[PF_FloatR11G11B10	].Supported = true;
	GPixelFormats[PF_FloatR11G11B10	].BlockBytes = 4;

	GPixelFormats[PF_V8U8			].PlatformFormat = (uint32)TextureFormat::RG8Snorm;
	GPixelFormats[PF_BC5			].PlatformFormat = (uint32)TextureFormat::BC5RGUnorm;
	GPixelFormats[PF_A1				].PlatformFormat = (uint32)TextureFormat::Undefined; // Not supported for rendering.
	GPixelFormats[PF_A1				].Supported = false;
	GPixelFormats[PF_A8				].PlatformFormat = (uint32)TextureFormat::R8Unorm;
	GPixelFormats[PF_R32_UINT		].PlatformFormat = (uint32)TextureFormat::R32Uint;
	GPixelFormats[PF_R32_SINT		].PlatformFormat = (uint32)TextureFormat::R32Sint;

	GPixelFormats[PF_R16_UINT		].PlatformFormat = (uint32)TextureFormat::R16Uint;
	GPixelFormats[PF_R16_SINT		].PlatformFormat = (uint32)TextureFormat::R16Sint;
	GPixelFormats[PF_R16G16B16A16_UINT].PlatformFormat = (uint32)TextureFormat::RGBA16Uint;
	GPixelFormats[PF_R16G16B16A16_SINT].PlatformFormat = (uint32)TextureFormat::RGBA16Sint;

	GPixelFormats[PF_R5G6B5_UNORM	].PlatformFormat = (uint32)TextureFormat::Undefined;
	GPixelFormats[PF_R5G6B5_UNORM	].Supported = false;
	GPixelFormats[PF_B5G5R5A1_UNORM ].PlatformFormat = (uint32)TextureFormat::Undefined;
	GPixelFormats[PF_B5G5R5A1_UNORM ].Supported = false;
	GPixelFormats[PF_R8G8B8A8		].PlatformFormat = (uint32)TextureFormat::RGBA8Unorm;
	GPixelFormats[PF_R8G8B8A8_UINT	].PlatformFormat = (uint32)TextureFormat::RGBA8Uint;
	GPixelFormats[PF_R8G8B8A8_SNORM	].PlatformFormat = (uint32)TextureFormat::RGBA8Snorm;

	GPixelFormats[PF_R8G8			].PlatformFormat = (uint32)TextureFormat::RG8Unorm;
	GPixelFormats[PF_R32G32B32A32_UINT].PlatformFormat = (uint32)TextureFormat::RGBA32Uint;
	GPixelFormats[PF_R16G16_UINT	].PlatformFormat = (uint32)TextureFormat::RG16Uint;
	GPixelFormats[PF_R16G16_SINT	].PlatformFormat = (uint32)TextureFormat::RG16Sint;
	GPixelFormats[PF_R32G32_UINT	].PlatformFormat = (uint32)TextureFormat::RG32Uint;

	GPixelFormats[PF_BC6H			].PlatformFormat = (uint32)TextureFormat::BC6HRGBUfloat;
	GPixelFormats[PF_BC7			].PlatformFormat = (uint32)TextureFormat::BC7RGBAUnorm;
	GPixelFormats[PF_R8_UINT		].PlatformFormat = (uint32)TextureFormat::R8Uint;
	GPixelFormats[PF_R8				].PlatformFormat = (uint32)TextureFormat::R8Unorm;

	GPixelFormats[PF_R16G16B16A16_UNORM].PlatformFormat = (uint32)TextureFormat::RGBA16Float; // hmm no Unorm
	GPixelFormats[PF_R16G16B16A16_SNORM].PlatformFormat = (uint32)TextureFormat::RGBA16Float; // hmm no Snorm

	GPixelFormats[PF_NV12].PlatformFormat = (uint32)TextureFormat::Undefined;
	GPixelFormats[PF_NV12].Supported = false;

	GPixelFormats[PF_G16R16_SNORM	].PlatformFormat = (uint32)TextureFormat::Undefined; // no Snorm
	GPixelFormats[PF_G16R16_SNORM	].Supported = false;
	GPixelFormats[PF_R8G8_UINT		].PlatformFormat = (uint32)TextureFormat::RG8Uint;
	GPixelFormats[PF_R32G32B32_UINT	].PlatformFormat = (uint32)TextureFormat::RGBA32Uint;
	GPixelFormats[PF_R32G32B32_SINT	].PlatformFormat = (uint32)TextureFormat::RGBA32Sint;
	GPixelFormats[PF_R32G32B32F		].PlatformFormat = (uint32)TextureFormat::RGBA32Float;
	GPixelFormats[PF_R8_SINT		].PlatformFormat = (uint32)TextureFormat::R8Sint;

	GPixelFormats[PF_R9G9B9EXP5	    ].PlatformFormat = (uint32)TextureFormat::RGB9E5Ufloat;

	GPixelFormats[PF_P010			].PlatformFormat = (uint32)TextureFormat::Undefined;
	GPixelFormats[PF_P010			].Supported = false;

}


void FWebGPURHI::Init()
{
	while (!bIsWgpuInitialized)
	{
		printf("WAITING!\n");
#if PLATFORM_WASM
		emscripten_current_thread_process_queued_calls();
		emscripten_thread_sleep(100);
#endif
	}
	printf("YESS!\n");

	WebGPUGlobals.Queue = WebGPUGlobals.Device.GetQueue();


printf("ShaderPlatfortm = %d\n", (int)GMaxRHIShaderPlatform);
	GMaxRHIFeatureLevel = GetMaxSupportedFeatureLevel(GMaxRHIShaderPlatform);
	GShaderPlatformForFeatureLevel[GMaxRHIFeatureLevel] = GMaxRHIShaderPlatform;
	
	GRHIVendorId = 1;

	check(!GIsRHIInitialized);

	// do not do this at least on dedicated server; clients with -NullRHI may need additional consideration
#if !WITH_EDITOR
	if (!IsRunningDedicatedServer())
#endif
	{
		FRenderResource::InitPreRHIResources();
	}

	Encoder = WebGPUGlobals.Device.CreateCommandEncoder();

	GIsRHIInitialized = true;
}


void FWebGPURHI::Shutdown()
{
}

void FWebGPURHI::RHIEndFrame(const FRHIEndFrameArgs& Args)
{
	WebGPUGlobals.FrameNum++;

//	printf("[%d] RHIEndFrame\n", WebGPUGlobals.FrameNum);


//	printf("============= frame %d, %d buffers\n", WebGPUGlobals.FrameNum, WebGPUGlobals.BuffersToDelete[WebGPUGlobals.FrameNum & 3].Num());
	
	TArray<wgpu::Buffer>& Buffers = WebGPUGlobals.BuffersToDelete[WebGPUGlobals.FrameNum & 3];
	for (int Index = 0; Index < Buffers.Num(); Index++)
	{
		if (Buffers[Index].Get())
		{
			Buffers[Index].Destroy();
		}
	}
	Buffers.Empty();
	TArray<wgpu::Texture>& Textures = WebGPUGlobals.TexturesToDelete[WebGPUGlobals.FrameNum & 3];
	for (int Index = 0; Index < Textures.Num(); Index++)
	{
		if (Textures[Index].Get())
		{
			Textures[Index].Destroy();
		}
	}
	Textures.Empty();
}

/**
 * Return a shared large static buffer that can be used to return from any 
 * function that needs to return a valid pointer (but can be garbage data)
 */
void* FWebGPURHI::GetStaticBuffer(size_t Size)
{
#if !WITH_EDITOR
	static bool bLogOnce = false;

	if (!bLogOnce && (IsRunningDedicatedServer()))
	{
		UE_LOGF(LogRHI, Log, "NullRHI preferably does not allocate memory on the server. Try to change the caller to avoid doing allocs in when FApp::ShouldUseNullRHI() is true.");
		bLogOnce = true;
	}
#endif

	MemoryBuffer.Reserve(Size);
	return MemoryBuffer.GetData();
}

void* FWebGPURHI::GetStaticTextureBuffer(int32 SizeX, int32 SizeY, EPixelFormat Format, uint32& DestStride, uint64* OutLockedByteCount)
{
	size_t Size = CalculateImageBytes(SizeX, SizeY, 0, Format);
	if (OutLockedByteCount)
	{
		*OutLockedByteCount = Size;
	}
	DestStride = Size / SizeY;
	return GetStaticBuffer(Size);
}
