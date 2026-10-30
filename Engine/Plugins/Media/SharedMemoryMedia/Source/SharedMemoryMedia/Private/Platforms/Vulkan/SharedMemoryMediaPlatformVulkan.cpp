// Copyright Epic Games, Inc. All Rights Reserved.

#include "SharedMemoryMediaPlatformVulkan.h"

// Only where the Build.cs makes the Vulkan headers available
#if WITH_SHARED_MEMORY_MEDIA_VULKAN

#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "DynamicRHI.h"
#include "HAL/CriticalSection.h"
#include "IVulkanDynamicRHI.h"
#include "Misc/ScopeLock.h"
#include "PixelFormat.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "RHIResources.h"

#include "SharedMemoryMediaModule.h"

#include <atomic>

#if PLATFORM_WINDOWS
	#include "Windows/WindowsHWrapper.h"
	#include "Windows/AllowWindowsPlatformTypes.h"
	THIRD_PARTY_INCLUDES_START
	#include "vulkan/vulkan_win32.h"
	THIRD_PARTY_INCLUDES_END
	#include "Windows/HideWindowsPlatformTypes.h"
#elif PLATFORM_LINUX
	#include "HAL/Runnable.h"
	#include "HAL/RunnableThread.h"

	#include <errno.h>
	#include <poll.h>
	#include <stddef.h>
	#include <string.h>
	#include <sys/socket.h>
	#include <sys/time.h>
	#include <sys/un.h>
	#include <unistd.h>
#endif

// This should run when the module starts and register the creation function for this rhi platform.
bool FSharedMemoryMediaPlatformVulkan::bRegistered = FSharedMemoryMediaPlatformFactory::Get()->RegisterPlatformForRhi(
	ERHIInterfaceType::Vulkan, &FSharedMemoryMediaPlatformVulkan::CreateInstance);

namespace UE::SharedMemoryMediaVulkan::Private
{
#if PLATFORM_WINDOWS
	constexpr VkExternalMemoryHandleTypeFlagBits SharedHandleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
	constexpr const ANSICHAR* ExternalMemoryExtensionName = VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME;
#else
	constexpr VkExternalMemoryHandleTypeFlagBits SharedHandleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
	constexpr const ANSICHAR* ExternalMemoryExtensionName = VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME;
#endif

	/** Transfer for the copies in and out. Sampled because the RHI creates a default view of every texture. */
	constexpr VkImageUsageFlags SharedImageUsage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

	/**
	 * Layout every process hands a shared image over in. It is what the RHI tracks for SRVMask access on a sampled image,
	 * the state BeginSharedAccess and EndSharedAccess are called in.
	 */
	constexpr VkImageLayout SharedImageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

	/** What a receiver needs to create an image identical to the sender's and import its memory. */
	struct FSharedTextureInfo
	{
		// SMMV - Shared Memory Media Vulkan
		static constexpr uint32 MAGIC = 0x534D4D56;
		static constexpr uint32 CurrentVersion = 1;

		/** Written last by the sender, cleared when the texture is released */
		uint32 Magic = 0;
		uint32 Version = CurrentVersion;

		/** Opaque handles only import on the same device and driver */
		uint8 DeviceUUID[VK_UUID_SIZE] = {};
		uint8 DriverUUID[VK_UUID_SIZE] = {};

		/** EPixelFormat of the texture */
		uint32 PixelFormat = PF_Unknown;

		/** Whether the captured texture was sRGB. The image itself always uses the format's linear VkFormat. */
		uint32 bSrgb = 0;

		/** VkImageCreateInfo parameters that are not the same for every shared image */
		uint32 ImageFormat = VK_FORMAT_UNDEFINED;
		uint32 Width = 0;
		uint32 Height = 0;
		uint32 Tiling = VK_IMAGE_TILING_OPTIMAL;
		uint32 Usage = SharedImageUsage;
		uint32 CreateFlags = 0;

		/** Layout the image is handed over in, between the processes */
		uint32 Layout = SharedImageLayout;

		/** VkExternalMemoryHandleTypeFlagBits of the memory handle */
		uint32 HandleType = SharedHandleType;

		/** An opaque import must use the exporter's allocation size and memory type. The allocation is dedicated. */
		uint64 AllocationSize = 0;
		uint32 MemoryTypeIndex = 0;
		uint32 Padding = 0;
	};

	/** Vulkan objects behind one shared texture. The RHI texture that wraps them owns them, through its delete callback. */
	struct FSharedVulkanImage
	{
		VkImage Image = VK_NULL_HANDLE;
		VkDeviceMemory Memory = VK_NULL_HANDLE;
	};

	/** The Vulkan entry points this platform uses, from the RHI's device */
	class FVulkanApi
	{
	public:
		static const FVulkanApi& Get()
		{
			static const FVulkanApi Api;
			return Api;
		}

		VkDevice Device = VK_NULL_HANDLE;
		VkPhysicalDevice PhysicalDevice = VK_NULL_HANDLE;
		const VkAllocationCallbacks* Allocator = nullptr;
		uint32 GraphicsQueueFamilyIndex = 0;
		uint8 DeviceUUID[VK_UUID_SIZE] = {};
		uint8 DriverUUID[VK_UUID_SIZE] = {};
		VkPhysicalDeviceMemoryProperties MemoryProperties = {};

		/** False if the RHI did not enable the external memory extension of this platform */
		bool bSupportsExternalMemory = false;

		PFN_vkGetPhysicalDeviceImageFormatProperties2 GetPhysicalDeviceImageFormatProperties2 = nullptr;
		PFN_vkCreateImage CreateImage = nullptr;
		PFN_vkDestroyImage DestroyImage = nullptr;
		PFN_vkGetImageMemoryRequirements2 GetImageMemoryRequirements2 = nullptr;
		PFN_vkAllocateMemory AllocateMemory = nullptr;
		PFN_vkFreeMemory FreeMemory = nullptr;
		PFN_vkBindImageMemory BindImageMemory = nullptr;
		PFN_vkCmdPipelineBarrier CmdPipelineBarrier = nullptr;
#if PLATFORM_WINDOWS
		PFN_vkGetMemoryWin32HandleKHR GetMemoryWin32HandleKHR = nullptr;
#else
		PFN_vkGetMemoryFdKHR GetMemoryFdKHR = nullptr;
#endif

	private:

		template <typename FunctionType>
		static void LoadDeviceFunction(FunctionType& OutFunction, const ANSICHAR* Name)
		{
			OutFunction = reinterpret_cast<FunctionType>(GetIVulkanDynamicRHI()->RHIGetVkDeviceProcAddr(Name));
		}

		template <typename FunctionType>
		static void LoadInstanceFunction(FunctionType& OutFunction, const ANSICHAR* Name)
		{
			OutFunction = reinterpret_cast<FunctionType>(GetIVulkanDynamicRHI()->RHIGetVkInstanceProcAddr(Name));
		}

		FVulkanApi()
		{
			IVulkanDynamicRHI* VulkanRHI = GetIVulkanDynamicRHI();

			Device = VulkanRHI->RHIGetVkDevice();
			PhysicalDevice = VulkanRHI->RHIGetVkPhysicalDevice();
			Allocator = VulkanRHI->RHIGetVkAllocationCallbacks();
			GraphicsQueueFamilyIndex = VulkanRHI->RHIGetGraphicsQueueFamilyIndex();

			PFN_vkGetPhysicalDeviceProperties2 GetPhysicalDeviceProperties2 = nullptr;
			PFN_vkGetPhysicalDeviceMemoryProperties GetPhysicalDeviceMemoryProperties = nullptr;
			LoadInstanceFunction(GetPhysicalDeviceProperties2, "vkGetPhysicalDeviceProperties2");
			LoadInstanceFunction(GetPhysicalDeviceMemoryProperties, "vkGetPhysicalDeviceMemoryProperties");
			LoadInstanceFunction(GetPhysicalDeviceImageFormatProperties2, "vkGetPhysicalDeviceImageFormatProperties2");

			LoadDeviceFunction(CreateImage, "vkCreateImage");
			LoadDeviceFunction(DestroyImage, "vkDestroyImage");
			LoadDeviceFunction(GetImageMemoryRequirements2, "vkGetImageMemoryRequirements2");
			LoadDeviceFunction(AllocateMemory, "vkAllocateMemory");
			LoadDeviceFunction(FreeMemory, "vkFreeMemory");
			LoadDeviceFunction(BindImageMemory, "vkBindImageMemory");
			LoadDeviceFunction(CmdPipelineBarrier, "vkCmdPipelineBarrier");
#if PLATFORM_WINDOWS
			LoadDeviceFunction(GetMemoryWin32HandleKHR, "vkGetMemoryWin32HandleKHR");
			const bool bHasHandleFunction = GetMemoryWin32HandleKHR != nullptr;
#else
			LoadDeviceFunction(GetMemoryFdKHR, "vkGetMemoryFdKHR");
			const bool bHasHandleFunction = GetMemoryFdKHR != nullptr;
#endif

			if (GetPhysicalDeviceProperties2)
			{
				VkPhysicalDeviceIDProperties IdProperties{};
				IdProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;

				VkPhysicalDeviceProperties2 Properties{};
				Properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
				Properties.pNext = &IdProperties;

				GetPhysicalDeviceProperties2(PhysicalDevice, &Properties);

				FMemory::Memcpy(DeviceUUID, IdProperties.deviceUUID, VK_UUID_SIZE);
				FMemory::Memcpy(DriverUUID, IdProperties.driverUUID, VK_UUID_SIZE);
			}

			if (GetPhysicalDeviceMemoryProperties)
			{
				GetPhysicalDeviceMemoryProperties(PhysicalDevice, &MemoryProperties);
			}

			const bool bExtensionLoaded = VulkanRHI->RHIGetLoadedDeviceExtensions().Contains(FAnsiString(ExternalMemoryExtensionName));

			bSupportsExternalMemory = bExtensionLoaded && bHasHandleFunction && GetPhysicalDeviceProperties2 && GetPhysicalDeviceMemoryProperties
				&& GetPhysicalDeviceImageFormatProperties2 && CreateImage && DestroyImage && GetImageMemoryRequirements2 && AllocateMemory
				&& FreeMemory && BindImageMemory && CmdPipelineBarrier;

			UE_CLOGF(!bSupportsExternalMemory, LogSharedMemoryMedia, Error,
				"The Vulkan RHI did not enable %s on this device, so SharedMemoryMedia cannot share textures.", ExternalMemoryExtensionName);
		}
	};

	/** Destroys shared images once the GPU no longer uses them. */
	class FDeferredImageRelease
	{
	public:

		/** Never destroyed, so that no ticker is touched at exit. Images still pending then go with the process. */
		static FDeferredImageRelease& Get()
		{
			static FDeferredImageRelease* Instance = new FDeferredImageRelease();
			return *Instance;
		}

		/**
		 * Takes ownership of an image whose RHI texture was deleted. That happens on the RHI submission pipe after the command
		 * lists that last used it were submitted, but possibly before the GPU executed them.
		 */
		void Enqueue(FSharedVulkanImage* SharedImage)
		{
			bool bStartTicker = false;
			{
				FScopeLock Lock(&CriticalSection);
				PendingImages.Add(SharedImage);
				bStartTicker = !bTickerActive;
				bTickerActive = true;
			}

			// Outside the lock, since the ticker calls Tick under its own locks
			if (bStartTicker)
			{
				FTSTicker::GetCoreTicker().AddTicker(TEXT("SharedMemoryMediaVulkanRelease"), 0.0f, [](float DeltaTime)
				{
					return FDeferredImageRelease::Get().Tick();
				});
			}
		}

		static void Destroy(FSharedVulkanImage* SharedImage)
		{
			const FVulkanApi& Api = FVulkanApi::Get();

			if (SharedImage->Image != VK_NULL_HANDLE)
			{
				Api.DestroyImage(Api.Device, SharedImage->Image, Api.Allocator);
			}

			if (SharedImage->Memory != VK_NULL_HANDLE)
			{
				Api.FreeMemory(Api.Device, SharedImage->Memory, Api.Allocator);
			}

			delete SharedImage;
		}

	private:

		/** Images released together, and a fence written after their last use */
		struct FBatch
		{
			TArray<FSharedVulkanImage*> Images;
			FGPUFenceRHIRef Fence;
			std::atomic<bool> bFenceWritten = false;
		};

		/** Game thread. Returns false, which removes the ticker, once nothing is left. */
		bool Tick()
		{
			// At shutdown the images are left to the process.
			if (!GIsRHIInitialized || IsEngineExitRequested())
			{
				return true;
			}

			TSharedPtr<FBatch, ESPMode::ThreadSafe> NewBatch;
			TArray<FSharedVulkanImage*> ImagesToDestroy;
			{
				FScopeLock Lock(&CriticalSection);

				if (PendingImages.Num())
				{
					NewBatch = MakeShared<FBatch, ESPMode::ThreadSafe>();
					NewBatch->Images = MoveTemp(PendingImages);
					PendingImages.Reset();
					Batches.Add(NewBatch.ToSharedRef());
				}

				for (int32 BatchIdx = Batches.Num() - 1; BatchIdx >= 0; --BatchIdx)
				{
					const TSharedRef<FBatch, ESPMode::ThreadSafe>& Batch = Batches[BatchIdx];

					if (Batch->bFenceWritten && Batch->Fence->Poll())
					{
						ImagesToDestroy.Append(Batch->Images);
						Batches.RemoveAtSwap(BatchIdx);
					}
				}

				if (PendingImages.IsEmpty() && Batches.IsEmpty())
				{
					bTickerActive = false;
				}
			}

			if (NewBatch.IsValid())
			{
				// Written after the texture's last use was submitted, so it signals once the GPU is done with it.
				ENQUEUE_RENDER_COMMAND(SharedMemoryMediaVulkanReleaseFence)([NewBatch](FRHICommandListImmediate& RHICmdList)
				{
					NewBatch->Fence = RHICreateGPUFence(TEXT("SharedMemoryMediaVulkanRelease"));
					RHICmdList.WriteGPUFence(NewBatch->Fence);
					NewBatch->bFenceWritten = true;
				});
			}

			for (FSharedVulkanImage* SharedImage : ImagesToDestroy)
			{
				Destroy(SharedImage);
			}

			FScopeLock Lock(&CriticalSection);
			return bTickerActive;
		}

		FCriticalSection CriticalSection;
		TArray<FSharedVulkanImage*> PendingImages;
		TArray<TSharedRef<FBatch, ESPMode::ThreadSafe>> Batches;
		bool bTickerActive = false;
	};

	/** Name of the region with a texture's FSharedTextureInfo. MapNamedSharedMemoryRegion only keeps a bare Guid name session local on Windows (no admin rights), so it is a Guid derived from the texture's. */
	FString GetTextureInfoRegionName(const FGuid& TextureGuid)
	{
		const FGuid InfoGuid(TextureGuid.A ^ FSharedTextureInfo::MAGIC, TextureGuid.B, TextureGuid.C, TextureGuid.D);
		return InfoGuid.ToString(EGuidFormats::DigitsWithHyphensInBraces);
	}

	/** Name of the NT handle (Windows) or abstract socket (Linux) that gives access to a texture's memory */
	FString GetSharedHandleName(const FGuid& TextureGuid)
	{
#if PLATFORM_WINDOWS
		return FString::Printf(TEXT("Global\\SharedMemoryMediaVulkan_%s"), *TextureGuid.ToString(EGuidFormats::DigitsWithHyphensInBraces));
#else
		return FString::Printf(TEXT("SharedMemoryMediaVulkan_%s"), *TextureGuid.ToString(EGuidFormats::DigitsWithHyphensInBraces));
#endif
	}

	/** Reads the info a sender published for a texture. False if there is none, e.g. the sender does not use Vulkan. */
	bool ReadSharedTextureInfo(const FGuid& TextureGuid, FSharedTextureInfo& OutInfo)
	{
#if !NO_LOGGING
		// Not finding the region is an expected outcome, don't let LogHAL warn about it.
		const ELogVerbosity::Type LogHALVerbosity = LogHAL.GetVerbosity();
		LogHAL.SetVerbosity(ELogVerbosity::Error);
#endif // !NO_LOGGING

		FPlatformMemory::FSharedMemoryRegion* Region = FPlatformMemory::MapNamedSharedMemoryRegion(
			GetTextureInfoRegionName(TextureGuid), false /* bCreate */, FPlatformMemory::ESharedMemoryAccess::Read, sizeof(FSharedTextureInfo));

#if !NO_LOGGING
		LogHAL.SetVerbosity(LogHALVerbosity);
#endif // !NO_LOGGING

		if (!Region)
		{
			return false;
		}

		FMemory::Memcpy(&OutInfo, Region->GetAddress(), sizeof(FSharedTextureInfo));
		FPlatformMemory::UnmapNamedSharedMemoryRegion(Region);

		return OutInfo.Magic == FSharedTextureInfo::MAGIC && OutInfo.Version == FSharedTextureInfo::CurrentVersion;
	}

	/** True if the device can export and import images like the one described */
	bool CanShareImage(const FVulkanApi& Api, const FSharedTextureInfo& Info)
	{
		VkPhysicalDeviceExternalImageFormatInfo ExternalFormatInfo{};
		ExternalFormatInfo.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO;
		ExternalFormatInfo.handleType = VkExternalMemoryHandleTypeFlagBits(Info.HandleType);

		VkPhysicalDeviceImageFormatInfo2 FormatInfo{};
		FormatInfo.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2;
		FormatInfo.pNext = &ExternalFormatInfo;
		FormatInfo.format = VkFormat(Info.ImageFormat);
		FormatInfo.type = VK_IMAGE_TYPE_2D;
		FormatInfo.tiling = VkImageTiling(Info.Tiling);
		FormatInfo.usage = Info.Usage;
		FormatInfo.flags = Info.CreateFlags;

		VkExternalImageFormatProperties ExternalProperties{};
		ExternalProperties.sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES;

		VkImageFormatProperties2 Properties{};
		Properties.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2;
		Properties.pNext = &ExternalProperties;

		if (Api.GetPhysicalDeviceImageFormatProperties2(Api.PhysicalDevice, &FormatInfo, &Properties) != VK_SUCCESS)
		{
			return false;
		}

		const VkExternalMemoryFeatureFlags Features = ExternalProperties.externalMemoryProperties.externalMemoryFeatures;
		const VkExternalMemoryFeatureFlags RequiredFeatures = VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT | VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT;

		return (Features & RequiredFeatures) == RequiredFeatures
			&& Info.Width <= Properties.imageFormatProperties.maxExtent.width
			&& Info.Height <= Properties.imageFormatProperties.maxExtent.height;
	}

	/** Creates an image from the shared info. The sender and its receivers create identical images, which external memory requires. */
	VkImage CreateSharedImage(const FVulkanApi& Api, const FSharedTextureInfo& Info)
	{
		VkExternalMemoryImageCreateInfo ExternalInfo{};
		ExternalInfo.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
		ExternalInfo.handleTypes = Info.HandleType;

		VkImageCreateInfo CreateInfo{};
		CreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
		CreateInfo.pNext = &ExternalInfo;
		CreateInfo.flags = Info.CreateFlags;
		CreateInfo.imageType = VK_IMAGE_TYPE_2D;
		CreateInfo.format = VkFormat(Info.ImageFormat);
		CreateInfo.extent = { Info.Width, Info.Height, 1 };
		CreateInfo.mipLevels = 1;
		CreateInfo.arrayLayers = 1;
		CreateInfo.samples = VK_SAMPLE_COUNT_1_BIT;
		CreateInfo.tiling = VkImageTiling(Info.Tiling);
		CreateInfo.usage = Info.Usage;
		CreateInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
		CreateInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

		VkImage Image = VK_NULL_HANDLE;
		const VkResult Result = Api.CreateImage(Api.Device, &CreateInfo, Api.Allocator, &Image);

		if (Result != VK_SUCCESS)
		{
			UE_LOGF(LogSharedMemoryMedia, Error, "vkCreateImage failed with %d for a %ux%u shared image of VkFormat %u.",
				int32(Result), Info.Width, Info.Height, Info.ImageFormat);

			return VK_NULL_HANDLE;
		}

		return Image;
	}

	/** Returns a device local memory type allowed by MemoryTypeBits, or the first allowed one */
	uint32 FindMemoryTypeIndex(const FVulkanApi& Api, uint32 MemoryTypeBits)
	{
		for (uint32 TypeIdx = 0; TypeIdx < Api.MemoryProperties.memoryTypeCount; ++TypeIdx)
		{
			if ((MemoryTypeBits & (1u << TypeIdx)) && (Api.MemoryProperties.memoryTypes[TypeIdx].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
			{
				return TypeIdx;
			}
		}

		return MemoryTypeBits ? FMath::CountTrailingZeros(MemoryTypeBits) : 0;
	}

	/** Wraps a shared image in an RHI texture, which takes ownership of it. Render thread only, the RHI records commands for the texture. */
	FTextureRHIRef CreateRHITexture(FSharedVulkanImage* SharedImage, const FSharedTextureInfo& Info)
	{
		check(IsInRenderingThread());

		FVulkanRHIExternalImageDeleteCallbackInfo DeleteCallbackInfo;
		DeleteCallbackInfo.UserData = SharedImage;
		DeleteCallbackInfo.Function = [](void* UserData)
		{
			FDeferredImageRelease::Get().Enqueue(static_cast<FSharedVulkanImage*>(UserData));
		};

		// No TexCreate_SRGB, so that the RHI's default view uses the image's format. The copies in and out are bitwise.
		return GetIVulkanDynamicRHI()->RHICreateTexture2DFromResource(
			EPixelFormat(Info.PixelFormat),
			Info.Width,
			Info.Height,
			1, // NumMips
			1, // NumSamples
			SharedImage->Image,
			TexCreate_DisableSRVCreation,
			FClearValueBinding::None,
			DeleteCallbackInfo
		);
	}

	/**
	 * Records the queue family ownership transfer that takes a shared image from the other processes (bAcquire) or gives
	 * it back to them. The layout does not change, so the RHI's tracking of the texture stays valid.
	 */
	void TransferOwnership(FRHICommandList& RHICmdList, FRHITexture* SharedTexture, bool bAcquire)
	{
		RHICmdList.EnqueueLambda(TEXT("SharedMemoryMediaVulkanOwnershipTransfer"),
			[Texture = FTextureRHIRef(SharedTexture), bAcquire](FRHICommandListBase& ExecutingCmdList)
		{
			IVulkanDynamicRHI* VulkanRHI = GetIVulkanDynamicRHI();
			const FVulkanApi& Api = FVulkanApi::Get();

			// Transfer accesses only, the copies in and out are the only uses of a shared image.
			constexpr VkAccessFlags TransferAccess = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;

			VkImageMemoryBarrier Barrier{};
			Barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
			Barrier.srcAccessMask = bAcquire ? 0 : TransferAccess;
			Barrier.dstAccessMask = bAcquire ? TransferAccess : 0;
			Barrier.oldLayout = SharedImageLayout;
			Barrier.newLayout = SharedImageLayout;
			Barrier.srcQueueFamilyIndex = bAcquire ? VK_QUEUE_FAMILY_EXTERNAL : Api.GraphicsQueueFamilyIndex;
			Barrier.dstQueueFamilyIndex = bAcquire ? Api.GraphicsQueueFamilyIndex : VK_QUEUE_FAMILY_EXTERNAL;
			Barrier.image = VulkanRHI->RHIGetVkImage(Texture);
			Barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

			const VkPipelineStageFlags SrcStage = bAcquire ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
			const VkPipelineStageFlags DstStage = bAcquire ? VK_PIPELINE_STAGE_ALL_COMMANDS_BIT : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;

			Api.CmdPipelineBarrier(VulkanRHI->RHIGetVkCommandBuffer(ExecutingCmdList), SrcStage, DstStage, 0, 0, nullptr, 0, nullptr, 1, &Barrier);
		});
	}

#if PLATFORM_LINUX
	/** Abstract socket address for a texture. Abstract names need no file and disappear with the socket. */
	socklen_t MakeSocketAddress(const FGuid& TextureGuid, sockaddr_un& OutAddress)
	{
		FMemory::Memzero(OutAddress);
		OutAddress.sun_family = AF_UNIX;

		// sun_path[0] stays zero, which is what makes the name abstract.
		const FTCHARToUTF8 Name(*GetSharedHandleName(TextureGuid));
		check(Name.Length() + 1 < int32(sizeof(OutAddress.sun_path)));
		FMemory::Memcpy(OutAddress.sun_path + 1, Name.Get(), Name.Length());

		return socklen_t(offsetof(sockaddr_un, sun_path) + 1 + Name.Length());
	}

	/**
	 * Hands the memory fds of a sender's shared textures to its receivers. An fd cannot be opened by name from another
	 * process, so each texture gets a listening abstract unix socket, and every connection from a process of the same
	 * user receives a copy of the fd (SCM_RIGHTS). pidfd_getfd would need ptrace rights over the sender, which the
	 * default Yama setting does not give to an unrelated process.
	 */
	class FFdBroker final : public FRunnable
	{
	public:

		FFdBroker()
		{
			Thread = FRunnableThread::Create(this, TEXT("SharedMemoryMediaVulkanFdBroker"), 64 * 1024);
		}

		virtual ~FFdBroker()
		{
			if (Thread)
			{
				Thread->Kill(true /* bShouldWait */);
				delete Thread;
				Thread = nullptr;
			}

			for (const FEntry& Entry : Entries)
			{
				close(Entry.ListenFd);
				close(Entry.MemoryFd);
			}
		}

		/** Starts serving MemoryFd for the texture. Takes ownership of MemoryFd, also on failure. */
		bool Add(const FGuid& TextureGuid, int32 MemoryFd)
		{
			// Non-blocking: if the fd number was reused for another listener between poll and accept, accept returns EAGAIN.
			const int32 ListenFd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);

			sockaddr_un Address;
			const socklen_t AddressLength = MakeSocketAddress(TextureGuid, Address);

			if (ListenFd < 0
				|| bind(ListenFd, reinterpret_cast<const sockaddr*>(&Address), AddressLength) != 0
				|| listen(ListenFd, 8) != 0)
			{
				UE_LOGF(LogSharedMemoryMedia, Error, "Could not listen on the socket for shared texture %ls: %s",
					*TextureGuid.ToString(), strerror(errno));

				if (ListenFd >= 0)
				{
					close(ListenFd);
				}

				close(MemoryFd);
				return false;
			}

			FScopeLock Lock(&CriticalSection);
			Entries.Add({ TextureGuid, ListenFd, MemoryFd });
			return true;
		}

		/** Stops serving the texture and closes its fds */
		void Remove(const FGuid& TextureGuid)
		{
			FScopeLock Lock(&CriticalSection);

			const int32 EntryIdx = Entries.IndexOfByPredicate([&TextureGuid](const FEntry& Entry) { return Entry.Guid == TextureGuid; });

			if (EntryIdx != INDEX_NONE)
			{
				close(Entries[EntryIdx].ListenFd);
				close(Entries[EntryIdx].MemoryFd);
				Entries.RemoveAtSwap(EntryIdx);
			}
		}

		/** Receiver side. Returns the fd of the texture's memory, owned by the caller, or -1. */
		static int32 ReceiveFd(const FGuid& TextureGuid, FString& OutError)
		{
			const int32 Socket = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

			if (Socket < 0)
			{
				OutError = FString::Printf(TEXT("socket failed: %s"), UTF8_TO_TCHAR(strerror(errno)));
				return -1;
			}

			// Bound the wait in case the sender stops answering. This runs on the game thread. A unix socket's connect waits
			// with the send timeout, and the receive below with the receive timeout.
			timeval Timeout{};
			Timeout.tv_sec = 1;
			setsockopt(Socket, SOL_SOCKET, SO_SNDTIMEO, &Timeout, sizeof(Timeout));
			setsockopt(Socket, SOL_SOCKET, SO_RCVTIMEO, &Timeout, sizeof(Timeout));

			sockaddr_un Address;
			const socklen_t AddressLength = MakeSocketAddress(TextureGuid, Address);

			if (connect(Socket, reinterpret_cast<const sockaddr*>(&Address), AddressLength) != 0)
			{
				OutError = FString::Printf(TEXT("connect to the sender's socket failed: %s"), UTF8_TO_TCHAR(strerror(errno)));
				close(Socket);
				return -1;
			}

			char Byte = 0;
			iovec Iov{ &Byte, 1 };
			alignas(cmsghdr) char Control[CMSG_SPACE(sizeof(int))] = {};

			msghdr Message{};
			Message.msg_iov = &Iov;
			Message.msg_iovlen = 1;
			Message.msg_control = Control;
			Message.msg_controllen = sizeof(Control);

			int32 MemoryFd = -1;

			if (recvmsg(Socket, &Message, MSG_CMSG_CLOEXEC) > 0)
			{
				for (cmsghdr* ControlHeader = CMSG_FIRSTHDR(&Message); ControlHeader; ControlHeader = CMSG_NXTHDR(&Message, ControlHeader))
				{
					if (ControlHeader->cmsg_level == SOL_SOCKET && ControlHeader->cmsg_type == SCM_RIGHTS)
					{
						FMemory::Memcpy(&MemoryFd, CMSG_DATA(ControlHeader), sizeof(int));
					}
				}
			}

			if (MemoryFd < 0)
			{
				OutError = FString::Printf(TEXT("the sender's socket did not send an fd: %s"), UTF8_TO_TCHAR(strerror(errno)));
			}

			close(Socket);
			return MemoryFd;
		}

		//~ Begin FRunnable interface
		virtual uint32 Run() override
		{
			while (!bStopping)
			{
				TArray<pollfd, TInlineAllocator<UE::SharedMemoryMedia::SenderNumBuffers>> PollFds;
				{
					FScopeLock Lock(&CriticalSection);

					for (const FEntry& Entry : Entries)
					{
						PollFds.Add({ Entry.ListenFd, POLLIN, 0 });
					}
				}

				if (PollFds.IsEmpty())
				{
					FPlatformProcess::SleepNoStats(0.1f);
					continue;
				}

				// The timeout bounds how long Stop and newly added textures wait.
				if (poll(PollFds.GetData(), PollFds.Num(), 100 /* ms */) <= 0)
				{
					continue;
				}

				for (const pollfd& PollFd : PollFds)
				{
					if (PollFd.revents & POLLIN)
					{
						ServeConnection(PollFd.fd);
					}
				}
			}

			return 0;
		}

		virtual void Stop() override
		{
			bStopping = true;
		}
		//~ End FRunnable interface

	private:

		struct FEntry
		{
			FGuid Guid;
			int32 ListenFd = -1;
			int32 MemoryFd = -1;
		};

		void ServeConnection(int32 ListenFd)
		{
			// Held while serving, so that Remove cannot close the fds in use.
			FScopeLock Lock(&CriticalSection);

			const FEntry* Entry = Entries.FindByPredicate([ListenFd](const FEntry& Candidate) { return Candidate.ListenFd == ListenFd; });

			if (!Entry)
			{
				return;
			}

			const int32 Connection = accept4(ListenFd, nullptr, nullptr, SOCK_CLOEXEC);

			// EAGAIN means no pending connection, so nothing to serve.
			if (Connection < 0)
			{
				return;
			}

			// Abstract sockets have no file permissions, so check who is asking.
			ucred PeerCredentials{};
			socklen_t PeerCredentialsLength = sizeof(PeerCredentials);

			if (getsockopt(Connection, SOL_SOCKET, SO_PEERCRED, &PeerCredentials, &PeerCredentialsLength) != 0 || PeerCredentials.uid != geteuid())
			{
				UE_LOGF(LogSharedMemoryMedia, Warning, "Refused shared texture %ls to process %d of another user.",
					*Entry->Guid.ToString(), int32(PeerCredentials.pid));

				close(Connection);
				return;
			}

			char Byte = 'M';
			iovec Iov{ &Byte, 1 };
			alignas(cmsghdr) char Control[CMSG_SPACE(sizeof(int))] = {};

			msghdr Message{};
			Message.msg_iov = &Iov;
			Message.msg_iovlen = 1;
			Message.msg_control = Control;
			Message.msg_controllen = sizeof(Control);

			cmsghdr* ControlHeader = CMSG_FIRSTHDR(&Message);
			ControlHeader->cmsg_level = SOL_SOCKET;
			ControlHeader->cmsg_type = SCM_RIGHTS;
			ControlHeader->cmsg_len = CMSG_LEN(sizeof(int));
			FMemory::Memcpy(CMSG_DATA(ControlHeader), &Entry->MemoryFd, sizeof(int));

			if (sendmsg(Connection, &Message, MSG_NOSIGNAL | MSG_DONTWAIT) < 0)
			{
				UE_LOGF(LogSharedMemoryMedia, Warning, "Could not send shared texture %ls to process %d: %s",
					*Entry->Guid.ToString(), int32(PeerCredentials.pid), strerror(errno));
			}

			close(Connection);
		}

		FCriticalSection CriticalSection;
		TArray<FEntry> Entries;
		std::atomic<bool> bStopping = false;
		FRunnableThread* Thread = nullptr;
	};
#endif // PLATFORM_LINUX
}

TSharedPtr<FSharedMemoryMediaPlatform> FSharedMemoryMediaPlatformVulkan::CreateInstance()
{
	return MakeShared<FSharedMemoryMediaPlatformVulkan>();
}

FSharedMemoryMediaPlatformVulkan::FSharedMemoryMediaPlatformVulkan()
{
	// Load the entry points and report a missing extension when the capture or player starts.
	UE::SharedMemoryMediaVulkan::Private::FVulkanApi::Get();
}

FSharedMemoryMediaPlatformVulkan::~FSharedMemoryMediaPlatformVulkan()
{
	for (uint32 BufferIdx = 0; BufferIdx < UE::SharedMemoryMedia::SenderNumBuffers; ++BufferIdx)
	{
		ReleaseSharedTexture(BufferIdx);
	}
}

FTextureRHIRef FSharedMemoryMediaPlatformVulkan::CreateSharedTexture(EPixelFormat Format, bool bSrgb, int32 Width, int32 Height, const FGuid& Guid, uint32 BufferIdx, bool bCrossGpu)
{
	using namespace UE::SharedMemoryMediaVulkan::Private;

	check(IsInRenderingThread());
	check(BufferIdx < UE::SharedMemoryMedia::SenderNumBuffers);
	check(!TextureInfoRegions[BufferIdx]);

	const FVulkanApi& Api = FVulkanApi::Get();

	if (!Api.bSupportsExternalMemory)
	{
		return nullptr;
	}

	FSharedTextureInfo Info;
	FMemory::Memcpy(Info.DeviceUUID, Api.DeviceUUID, VK_UUID_SIZE);
	FMemory::Memcpy(Info.DriverUUID, Api.DriverUUID, VK_UUID_SIZE);
	Info.PixelFormat = Format;
	Info.bSrgb = bSrgb ? 1 : 0;
	Info.ImageFormat = uint32(GPixelFormats[Format].PlatformFormat);
	Info.Width = uint32(Width);
	Info.Height = uint32(Height);

	if (Info.ImageFormat == VK_FORMAT_UNDEFINED || !CanShareImage(Api, Info))
	{
		UE_LOGF(LogSharedMemoryMedia, Error, "This Vulkan device cannot share %dx%d images of EPixelFormat %d (VkFormat %u) with other processes.",
			Width, Height, int32(Format), Info.ImageFormat);

		return nullptr;
	}

	FSharedVulkanImage* SharedImage = new FSharedVulkanImage();
	bool bSucceeded = false;

	// Nothing was submitted for the image yet if this fails, so it can be destroyed right away.
	ON_SCOPE_EXIT
	{
		if (!bSucceeded)
		{
			FDeferredImageRelease::Destroy(SharedImage);
		}
	};

	SharedImage->Image = CreateSharedImage(Api, Info);

	if (SharedImage->Image == VK_NULL_HANDLE)
	{
		return nullptr;
	}

	VkImageMemoryRequirementsInfo2 RequirementsInfo{};
	RequirementsInfo.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2;
	RequirementsInfo.image = SharedImage->Image;

	VkMemoryRequirements2 Requirements{};
	Requirements.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2;

	Api.GetImageMemoryRequirements2(Api.Device, &RequirementsInfo, &Requirements);

	Info.AllocationSize = Requirements.memoryRequirements.size;
	Info.MemoryTypeIndex = FindMemoryTypeIndex(Api, Requirements.memoryRequirements.memoryTypeBits);

	// Always dedicated, which some drivers require for external images, and which the receiver then also uses.
	VkMemoryDedicatedAllocateInfo DedicatedInfo{};
	DedicatedInfo.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
	DedicatedInfo.image = SharedImage->Image;

	VkExportMemoryAllocateInfo ExportInfo{};
	ExportInfo.sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO;
	ExportInfo.pNext = &DedicatedInfo;
	ExportInfo.handleTypes = SharedHandleType;

#if PLATFORM_WINDOWS
	const FString HandleName = GetSharedHandleName(Guid);

	VkExportMemoryWin32HandleInfoKHR ExportWin32Info{};
	ExportWin32Info.sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_WIN32_HANDLE_INFO_KHR;
	ExportWin32Info.pNext = ExportInfo.pNext;
	ExportWin32Info.dwAccess = GENERIC_ALL;
	ExportWin32Info.name = *HandleName;
	ExportInfo.pNext = &ExportWin32Info;
#endif

	VkMemoryAllocateInfo AllocateInfo{};
	AllocateInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	AllocateInfo.pNext = &ExportInfo;
	AllocateInfo.allocationSize = Info.AllocationSize;
	AllocateInfo.memoryTypeIndex = Info.MemoryTypeIndex;

	VkResult Result = Api.AllocateMemory(Api.Device, &AllocateInfo, Api.Allocator, &SharedImage->Memory);

	if (Result == VK_SUCCESS)
	{
		Result = Api.BindImageMemory(Api.Device, SharedImage->Image, SharedImage->Memory, 0);
	}

	if (Result != VK_SUCCESS)
	{
		UE_LOGF(LogSharedMemoryMedia, Error, "Allocating %llu bytes of exportable memory (type %u) for a %dx%d shared image failed with %d.",
			Info.AllocationSize, Info.MemoryTypeIndex, Width, Height, int32(Result));

		return nullptr;
	}

#if PLATFORM_WINDOWS
	VkMemoryGetWin32HandleInfoKHR GetHandleInfo{};
	GetHandleInfo.sType = VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR;
	GetHandleInfo.memory = SharedImage->Memory;
	GetHandleInfo.handleType = SharedHandleType;

	HANDLE SharedHandle = nullptr;
	Result = Api.GetMemoryWin32HandleKHR(Api.Device, &GetHandleInfo, &SharedHandle);

	if (Result != VK_SUCCESS || !SharedHandle)
	{
		UE_LOGF(LogSharedMemoryMedia, Error, "vkGetMemoryWin32HandleKHR(%ls) failed with %d.", *HandleName, int32(Result));
		return nullptr;
	}

	SharedHandles[BufferIdx] = SharedHandle;
#elif PLATFORM_LINUX
	VkMemoryGetFdInfoKHR GetFdInfo{};
	GetFdInfo.sType = VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR;
	GetFdInfo.memory = SharedImage->Memory;
	GetFdInfo.handleType = SharedHandleType;

	int MemoryFd = -1;
	Result = Api.GetMemoryFdKHR(Api.Device, &GetFdInfo, &MemoryFd);

	if (Result != VK_SUCCESS || MemoryFd < 0)
	{
		UE_LOGF(LogSharedMemoryMedia, Error, "vkGetMemoryFdKHR failed with %d.", int32(Result));
		return nullptr;
	}

	if (!FdBroker)
	{
		FdBroker = MakeUnique<FFdBroker>();
	}

	if (!FdBroker->Add(Guid, MemoryFd))
	{
		return nullptr;
	}
#endif

	SharedTextureGuids[BufferIdx] = Guid;

	FPlatformMemory::FSharedMemoryRegion* Region = FPlatformMemory::MapNamedSharedMemoryRegion(GetTextureInfoRegionName(Guid), true /* bCreate */,
		FPlatformMemory::ESharedMemoryAccess::Read | FPlatformMemory::ESharedMemoryAccess::Write, sizeof(FSharedTextureInfo));

	if (!Region)
	{
		UE_LOGF(LogSharedMemoryMedia, Error, "Could not create the shared memory region that describes shared texture %ls.", *Guid.ToString());
		ReleaseSharedTexture(BufferIdx);
		return nullptr;
	}

	TextureInfoRegions[BufferIdx] = Region;

	// The magic goes last, receivers ignore the region until it is there.
	FSharedTextureInfo* PublishedInfo = static_cast<FSharedTextureInfo*>(Region->GetAddress());
	FMemory::Memcpy(PublishedInfo, &Info, sizeof(FSharedTextureInfo));
	FPlatformMisc::MemoryBarrier();
	PublishedInfo->Magic = FSharedTextureInfo::MAGIC;

	bSucceeded = true;

	FTextureRHIRef Texture = CreateRHITexture(SharedImage, Info);

	// A new image is in the undefined layout, bring it to the state the RHI tracks for the texture. Then release it, so
	// that the first BeginSharedAccess has a release to match, like every later one.
	FRHICommandListImmediate& RHICmdList = FRHICommandListImmediate::Get();
	RHICmdList.Transition(FRHITransitionInfo(Texture, ERHIAccess::Discard, ERHIAccess::SRVMask));
	EndSharedAccess(RHICmdList, Texture);

	return Texture;
}

void FSharedMemoryMediaPlatformVulkan::ReleaseSharedTexture(uint32 BufferIdx)
{
	using namespace UE::SharedMemoryMediaVulkan::Private;

	check(BufferIdx < UE::SharedMemoryMedia::SenderNumBuffers);

	if (TextureInfoRegions[BufferIdx])
	{
		static_cast<FSharedTextureInfo*>(TextureInfoRegions[BufferIdx]->GetAddress())->Magic = 0;

		FPlatformMemory::UnmapNamedSharedMemoryRegion(TextureInfoRegions[BufferIdx]);
		TextureInfoRegions[BufferIdx] = nullptr;
	}

	// The image and its memory belong to the RHI texture. Receivers that imported the memory keep it alive.
#if PLATFORM_WINDOWS
	if (SharedHandles[BufferIdx])
	{
		::CloseHandle(SharedHandles[BufferIdx]);
		SharedHandles[BufferIdx] = nullptr;
	}
#elif PLATFORM_LINUX
	if (FdBroker && SharedTextureGuids[BufferIdx].IsValid())
	{
		FdBroker->Remove(SharedTextureGuids[BufferIdx]);
	}
#endif

	SharedTextureGuids[BufferIdx].Invalidate();
}

FTextureRHIRef FSharedMemoryMediaPlatformVulkan::OpenSharedTextureByGuid(const FGuid& Guid, FSharedMemoryMediaTextureDescription& OutTextureDescription)
{
	using namespace UE::SharedMemoryMediaVulkan::Private;

	const FVulkanApi& Api = FVulkanApi::Get();

	if (!Api.bSupportsExternalMemory)
	{
		return nullptr;
	}

	FSharedTextureInfo Info;

	if (!ReadSharedTextureInfo(Guid, Info))
	{
		LogOpenFailure(Guid, TEXT("the sender did not publish it as a Vulkan texture. Sender and receiver must both use the Vulkan RHI."));
		return nullptr;
	}

	if (FMemory::Memcmp(Info.DeviceUUID, Api.DeviceUUID, VK_UUID_SIZE) != 0 || FMemory::Memcmp(Info.DriverUUID, Api.DriverUUID, VK_UUID_SIZE) != 0)
	{
		LogOpenFailure(Guid, TEXT("the sender uses a different GPU or driver. Vulkan textures are only shared on the same GPU."));
		return nullptr;
	}

	if (Info.PixelFormat >= PF_MAX || uint32(GPixelFormats[Info.PixelFormat].PlatformFormat) != Info.ImageFormat || Info.HandleType != SharedHandleType
		|| Info.Layout != SharedImageLayout)
	{
		LogOpenFailure(Guid, FString::Printf(TEXT("its EPixelFormat %u, VkFormat %u, handle type 0x%x or layout %u do not match this process."),
			Info.PixelFormat, Info.ImageFormat, Info.HandleType, Info.Layout));

		return nullptr;
	}

	FSharedVulkanImage* SharedImage = new FSharedVulkanImage();
	bool bSucceeded = false;

	ON_SCOPE_EXIT
	{
		if (!bSucceeded)
		{
			FDeferredImageRelease::Destroy(SharedImage);
		}
	};

	SharedImage->Image = CreateSharedImage(Api, Info);

	if (SharedImage->Image == VK_NULL_HANDLE)
	{
		return nullptr;
	}

	VkMemoryDedicatedAllocateInfo DedicatedInfo{};
	DedicatedInfo.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
	DedicatedInfo.image = SharedImage->Image;

	VkMemoryAllocateInfo AllocateInfo{};
	AllocateInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	AllocateInfo.allocationSize = Info.AllocationSize;
	AllocateInfo.memoryTypeIndex = Info.MemoryTypeIndex;

#if PLATFORM_WINDOWS
	const FString HandleName = GetSharedHandleName(Guid);

	VkImportMemoryWin32HandleInfoKHR ImportInfo{};
	ImportInfo.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR;
	ImportInfo.pNext = &DedicatedInfo;
	ImportInfo.handleType = SharedHandleType;
	ImportInfo.name = *HandleName;
	AllocateInfo.pNext = &ImportInfo;

	VkResult Result = Api.AllocateMemory(Api.Device, &AllocateInfo, Api.Allocator, &SharedImage->Memory);
#elif PLATFORM_LINUX
	FString ReceiveError;
	const int32 MemoryFd = FFdBroker::ReceiveFd(Guid, ReceiveError);

	if (MemoryFd < 0)
	{
		LogOpenFailure(Guid, ReceiveError);
		return nullptr;
	}

	VkImportMemoryFdInfoKHR ImportInfo{};
	ImportInfo.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR;
	ImportInfo.pNext = &DedicatedInfo;
	ImportInfo.handleType = SharedHandleType;
	ImportInfo.fd = MemoryFd;
	AllocateInfo.pNext = &ImportInfo;

	VkResult Result = Api.AllocateMemory(Api.Device, &AllocateInfo, Api.Allocator, &SharedImage->Memory);

	// A successful import owns the fd
	if (Result != VK_SUCCESS)
	{
		close(MemoryFd);
	}
#endif

	if (Result == VK_SUCCESS)
	{
		Result = Api.BindImageMemory(Api.Device, SharedImage->Image, SharedImage->Memory, 0);
	}

	if (Result != VK_SUCCESS)
	{
		LogOpenFailure(Guid, FString::Printf(TEXT("importing its memory failed with %d."), int32(Result)));
		return nullptr;
	}

	bSucceeded = true;

	FTextureRHIRef Texture;

	// The RHI records commands for a new texture. The first BeginSharedAccess gives the image its layout and contents.
	ENQUEUE_RENDER_COMMAND(SharedMemoryMediaVulkanOpenTexture)([&Texture, SharedImage, Info](FRHICommandListImmediate& RHICmdList)
	{
		Texture = CreateRHITexture(SharedImage, Info);
	});

	// The player opens textures on the game thread and needs the texture now. It only happens when the sender (re)creates them.
	FlushRenderingCommands();

	OutTextureDescription.Width = Info.Width;
	OutTextureDescription.Height = Info.Height;
	OutTextureDescription.Format = EPixelFormat(Info.PixelFormat);
	OutTextureDescription.BytesPerPixel = GPixelFormats[Info.PixelFormat].BlockBytes;
	OutTextureDescription.Stride = OutTextureDescription.Width * OutTextureDescription.BytesPerPixel;
	OutTextureDescription.bSrgb = Info.bSrgb != 0;

	return Texture;
}

void FSharedMemoryMediaPlatformVulkan::BeginSharedAccess(FRHICommandList& RHICmdList, FRHITexture* SharedTexture)
{
	UE::SharedMemoryMediaVulkan::Private::TransferOwnership(RHICmdList, SharedTexture, true /* bAcquire */);
}

void FSharedMemoryMediaPlatformVulkan::EndSharedAccess(FRHICommandList& RHICmdList, FRHITexture* SharedTexture)
{
	UE::SharedMemoryMediaVulkan::Private::TransferOwnership(RHICmdList, SharedTexture, false /* bAcquire */);
}

bool FSharedMemoryMediaPlatformVulkan::NeedsSharedAccess() const
{
	return true;
}

void FSharedMemoryMediaPlatformVulkan::LogOpenFailure(const FGuid& Guid, const FString& Reason)
{
	bool bAlreadyReported = false;
	ReportedOpenFailures.Add(Guid, &bAlreadyReported);

	UE_CLOGF(!bAlreadyReported, LogSharedMemoryMedia, Error, "Could not open shared texture %ls: %ls", *Guid.ToString(), *Reason);
}

#endif // WITH_SHARED_MEMORY_MEDIA_VULKAN
