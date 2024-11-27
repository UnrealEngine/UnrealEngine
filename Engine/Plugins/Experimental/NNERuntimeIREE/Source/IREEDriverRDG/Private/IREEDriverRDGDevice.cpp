// Copyright Epic Games, Inc. All Rights Reserved.

#include "IREEDriverRDGDevice.h"

#ifdef WITH_IREE_DRIVER_RDG

#include "IREEDriverRDGCommandBuffer.h"
#include "IREEDriverRDGDescriptorSetLayout.h"
#include "IREEDriverRDGDeviceAllocator.h"
#include "IREEDriverRDGNoOpExecutableCache.h"
#include "IREEDriverRDGLog.h"
#include "IREEDriverRDGPipelineLayout.h"
#include "IREEDriverRDGSemaphore.h"

namespace UE::IREE::HAL::RDG
{

namespace Private
{

class FDevice
{
public:
	static iree_status_t Create(iree_allocator_t HostAllocator, const FString& BasePath, iree_hal_device_t** OutDevice)
	{
		check(OutDevice);
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());

		FDevice* Device;
		IREE_RETURN_IF_ERROR(iree_allocator_malloc(HostAllocator, sizeof(*Device), (void**)& Device));
		iree_hal_resource_initialize((const void*)&FDevice::VTable, &Device->Resource);

		Device->HostAllocator = HostAllocator;
		iree_status_t Status = DeviceAllocatorCreate(HostAllocator, &Device->DeviceAllocator);
		if (!iree_status_is_ok(Status))
		{
			iree_allocator_free(HostAllocator, Device);
			return Status;
		}

		Device->BasePath = BasePath;

		*OutDevice = (iree_hal_device_t*)Device;
		return Status;
	}

private:
	static FDevice* Cast(iree_hal_device_t* Device)
	{
		checkf(iree_hal_resource_is(Device, &FDevice::VTable), TEXT("FDevice: type does not match"));
		return (FDevice*)Device;
	}

	static void Destroy(iree_hal_device_t *BaseDevice)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		FDevice* Device = Cast(BaseDevice);
		iree_hal_resource_release(Device->DeviceAllocator);
		iree_allocator_free(Device->HostAllocator, Device);
	}

	static iree_string_view_t ID(iree_hal_device_t* Device)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_cstring_view("local-sync");
	}

	static iree_allocator_t GetHostAllocator(iree_hal_device_t* BaseDevice)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		FDevice* Device = Cast(BaseDevice);
		return Device->HostAllocator;
	}

	static iree_hal_allocator_t* GetDeviceAllocator(iree_hal_device_t* BaseDevice)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		FDevice* Device = Cast(BaseDevice);
		return Device->DeviceAllocator;
	}

	static void SetDeviceAllocator(iree_hal_device_t* BaseDevice, iree_hal_allocator_t* DeviceAllocator)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());

		Cast(BaseDevice)->DeviceAllocator = DeviceAllocator;
	}

	static void SetChannelProvider(iree_hal_device_t* BaseDevice, iree_hal_channel_provider_t* ChannelProvider)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		FDevice* Device = Cast(BaseDevice);
		Device->ChannelProvider = ChannelProvider;
	}

	static iree_status_t Trim(iree_hal_device_t* Device)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_ok_status();
	}

	static iree_status_t QueryInt64(iree_hal_device_t* Device,
									iree_string_view_t Category,
									iree_string_view_t Key,
									int64_t* OutValue)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s: category='%.*hs' key='%.*hs'"), StringCast<TCHAR>(__FUNCTION__).Get(), (int)Category.size, Category.data, (int)Key.size, Key.data);

		if (iree_string_view_equal(Category, iree_make_cstring_view("hal.executable.format"))) 
		{
			*OutValue = 1;
			return iree_ok_status();
		}
		return iree_make_status(IREE_STATUS_NOT_FOUND, 
								"Unknown device configuration category %.*s :: %.*s", 
								(int)Category.size, Category.data, (int)Key.size, Key.data);
	}

	static iree_status_t CreateChannel(iree_hal_device_t* BaseDevice,
										iree_hal_queue_affinity_t QueueAffinity,
										iree_hal_channel_params_t Params,
										iree_hal_channel_t **OutChannel)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t CreateCommandBuffer(iree_hal_device_t* BaseDevice,
												iree_hal_command_buffer_mode_t Mode,
												iree_hal_command_category_t CommandCategories,	
												iree_hal_queue_affinity_t QueueAffinity,
												iree_host_size_t BindingCapacity,
												iree_hal_command_buffer_t **OutBuffer)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		FDevice* Device = Cast(BaseDevice);
		return CommandBufferCreate(Device->HostAllocator, BaseDevice, Mode, CommandCategories, QueueAffinity, BindingCapacity, OutBuffer);
	}

	static iree_status_t CreateDescriptorSetLayout(iree_hal_device_t* BaseDevice,
													iree_hal_descriptor_set_layout_flags_t Flags,
													iree_host_size_t BindingCount,
													const iree_hal_descriptor_set_layout_binding_t *Bindings,
													iree_hal_descriptor_set_layout_t **OutDescriptorSetLayout)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());

		FDevice* Device = Cast(BaseDevice);
		return DescriptorSetLayoutCreate(Device->HostAllocator, OutDescriptorSetLayout);
	}

	static iree_status_t CreateEvent(iree_hal_device_t* BaseDevice,
										iree_hal_event_t **OutEvent)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t CreateExecutableCache(iree_hal_device_t* BaseDevice,
												iree_string_view_t Identifier,
												iree_loop_t Loop,
												iree_hal_executable_cache_t **OutExecutableCache)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());

		FDevice* Device = Cast(BaseDevice);
		return NoOpExecutableCacheCreate(Device->HostAllocator, Device->GetBasePath(), OutExecutableCache);
	}

	static iree_status_t ImportFile(iree_hal_device_t* BaseDevice,
									iree_hal_queue_affinity_t QueueAffinity,
									iree_hal_memory_access_t Access,
									iree_io_file_handle_t *Handle,
									iree_hal_external_file_flags_t Flags,
									iree_hal_file_t **OutFile)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t CreatePipelineLayout(iree_hal_device_t* BaseDevice,
												iree_host_size_t PushConstants,
												iree_host_size_t LayoutCount,
												iree_hal_descriptor_set_layout_t* const* SetLayouts,
												iree_hal_pipeline_layout_t **OutPipelineLayout)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());

		FDevice* Device = Cast(BaseDevice);
		return PipelineLayoutCreate(Device->HostAllocator, OutPipelineLayout);
	}

	static iree_status_t CreateSemaphore(iree_hal_device_t* BaseDevice,
											uint64_t InitialValue,
											iree_hal_semaphore_t **OutSemaphore)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		FDevice* Device = Cast(BaseDevice);
		return SemaphoreCreate(Device->HostAllocator, InitialValue, OutSemaphore);
	}

	static iree_hal_semaphore_compatibility_t QuerySemaphoreCompatibility(iree_hal_device_t* BaseDevice, iree_hal_semaphore_t* Semaphore)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return IREE_HAL_SEMAPHORE_COMPATIBILITY_NONE;
	}

	static iree_status_t QueueAlloca(iree_hal_device_t* BaseDevice,
										iree_hal_queue_affinity_t QueueAffinity,
										const iree_hal_semaphore_list_t WaitSemaphoreList,
										const iree_hal_semaphore_list_t SignalSemaphoreList,
										iree_hal_allocator_pool_t Pool,
										iree_hal_buffer_params_t Params,
										iree_device_size_t AllocationSize,
										iree_hal_buffer_t **OutBuffer)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_hal_allocator_allocate_buffer(iree_hal_device_allocator(BaseDevice), Params, AllocationSize, OutBuffer);
	}

	static iree_status_t QueueDealloca(iree_hal_device_t* BaseDevice,
										iree_hal_queue_affinity_t QueueAffinity,
										const iree_hal_semaphore_list_t WaitSemaphoreList,
										const iree_hal_semaphore_list_t SignalSemaphoreList,
										iree_hal_buffer_t *Buffer)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t QueueRead(iree_hal_device_t* BaseDevice,
									iree_hal_queue_affinity_t QueueAffinity,
									const iree_hal_semaphore_list_t WaitSemaphoreList,
									const iree_hal_semaphore_list_t SignalSemaphoreList,
									iree_hal_file_t* SourceFile,
									uint64_t SourceOffset,
									iree_hal_buffer_t* TargetBuffer,
									iree_device_size_t TargetOffset,
									iree_device_size_t Length,
									uint32_t Flags)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t QueueWrite(iree_hal_device_t* BaseDevice,
									iree_hal_queue_affinity_t QueueAffinity,
									const iree_hal_semaphore_list_t WaitSemaphoreList,
									const iree_hal_semaphore_list_t SignalSemaphoreList,
									iree_hal_buffer_t* SourceBuffer,
									iree_device_size_t SourceOffset,
									iree_hal_file_t* TargetFile,
									uint64_t TargetOffset,
									iree_device_size_t Length,
									uint32_t Flags)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}
	static iree_status_t QueueExecute(iree_hal_device_t* BaseDevice,
										iree_hal_queue_affinity_t QueueAffinity,
										const iree_hal_semaphore_list_t WaitSemaphoreList,
										const iree_hal_semaphore_list_t SignalSemaphoreList,
										iree_host_size_t CommandBufferCount,
										iree_hal_command_buffer_t* const* CommandBuffers)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		//return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
		return iree_ok_status();
	}

	static iree_status_t QueueFlush(iree_hal_device_t* BaseDevice,
									iree_hal_queue_affinity_t QueueAffinity)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t WaitSemaphore(iree_hal_device_t* BaseDevice,
										iree_hal_wait_mode_t WaitMode,
										const iree_hal_semaphore_list_t SemaphoreList,
										iree_timeout_t Timeout)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t ProfilingBegin(iree_hal_device_t* BaseDevice,
										const iree_hal_device_profiling_options_t* Options)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t ProfilingFlush(iree_hal_device_t* BaseDevice)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t ProfilingEnd(iree_hal_device_t* BaseDevice)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	iree_allocator_t GetHostAllocator() const
	{
		return HostAllocator;
	}

	FString GetBasePath() const
	{
		return BasePath;
	}

	static const iree_hal_device_vtable_t VTable;

	iree_hal_resource_t Resource;
	iree_allocator_t HostAllocator;
	iree_hal_allocator_t* DeviceAllocator;
	iree_hal_channel_provider_t* ChannelProvider;
	FString BasePath;
};

const iree_hal_device_vtable_t FDevice::VTable =
{
	.destroy = FDevice::Destroy,
	.id = FDevice::ID,
	.host_allocator = FDevice::GetHostAllocator,
	.device_allocator = FDevice::GetDeviceAllocator,
	.replace_device_allocator = FDevice::SetDeviceAllocator,
	.replace_channel_provider = FDevice::SetChannelProvider,
	.trim = FDevice::Trim,
	.query_i64 = FDevice::QueryInt64,
	.create_channel = FDevice::CreateChannel,
	.create_command_buffer = FDevice::CreateCommandBuffer,
	.create_descriptor_set_layout = FDevice::CreateDescriptorSetLayout,
	.create_event = FDevice::CreateEvent,
	.create_executable_cache = FDevice::CreateExecutableCache,
	.import_file = FDevice::ImportFile,
	.create_pipeline_layout = FDevice::CreatePipelineLayout,
	.create_semaphore = FDevice::CreateSemaphore,
	.query_semaphore_compatibility = FDevice::QuerySemaphoreCompatibility,
	.queue_alloca = FDevice::QueueAlloca,
	.queue_dealloca = FDevice::QueueDealloca,
	.queue_read = FDevice::QueueRead,
	.queue_write = FDevice::QueueWrite,
	.queue_execute = FDevice::QueueExecute,
	.queue_flush = FDevice::QueueFlush,
	.wait_semaphores = FDevice::WaitSemaphore,
	.profiling_begin = FDevice::ProfilingBegin,
	.profiling_flush = FDevice::ProfilingFlush,
	.profiling_end = FDevice::ProfilingEnd
};

} // namespace Private

iree_status_t DeviceCreate(iree_allocator_t HostAllocator, const FString& BasePath, iree_hal_device_t** OutDevice)
{
	return Private::FDevice::Create(HostAllocator, BasePath, OutDevice);
}

} // UE::IREE

#endif // WITH_IREE_DRIVER_RDG