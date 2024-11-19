// Copyright Epic Games, Inc. All Rights Reserved.

#include "IREEDriverRDGDeviceAllocator.h"

#ifdef WITH_IREE_DRIVER_RDG

#include "IREEDriverRDGBuffer.h"
#include "IREEDriverRDGLog.h"

namespace UE::IREE::HAL::RDG
{

namespace Private
{

class FDeviceAllocator
{
public:
	static iree_status_t Create(iree_allocator_t HostAllocator, iree_hal_allocator_t** OutDeviceAllocator)
	{
		check(OutDeviceAllocator);
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());

		FDeviceAllocator* DeviceAllocator;
		IREE_RETURN_IF_ERROR(iree_allocator_malloc(HostAllocator, sizeof(*DeviceAllocator), (void**)&DeviceAllocator));
		iree_hal_resource_initialize((const void*)&FDeviceAllocator::VTable, &DeviceAllocator->Resource);
		DeviceAllocator->HostAllocator = HostAllocator;

		*OutDeviceAllocator = (iree_hal_allocator_t*)DeviceAllocator;
		return iree_ok_status();
	}

	void SetGraphBuilder(FRDGBuilder& InGraphBuilder)
	{
		check(GraphBuilder == nullptr);
		GraphBuilder = &InGraphBuilder;
	}

	FRDGBuilder& GetGraphBuilder() const
	{
		check(GraphBuilder);
		return *GraphBuilder;
	}

	void ResetGraphBuilder()
	{
		check(GraphBuilder);
		GraphBuilder = nullptr;
	}

private:
	static FDeviceAllocator* Cast(const iree_hal_allocator_t* Allocator)
	{
		checkf(iree_hal_resource_is(Allocator, &FDeviceAllocator::VTable), TEXT("FDeviceAllocator: type does not match"));
		return (FDeviceAllocator*)Allocator;
	}

	static void Destroy(iree_hal_allocator_t *BaseAllocator)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		FDeviceAllocator* Allocator = Cast(BaseAllocator);
		iree_allocator_free(Allocator->HostAllocator, Allocator);
	}

	static iree_allocator_t GetHostAllocator(const iree_hal_allocator_t* BaseAllocator)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		FDeviceAllocator* Allocator = Cast(BaseAllocator);
		return Allocator->HostAllocator;
	}

	static iree_status_t Trim(iree_hal_allocator_t* BaseAllocator)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static void QueryStatistics(iree_hal_allocator_t* BaseAllocator,
								iree_hal_allocator_statistics_t* OutStatistics)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
	}

	static iree_status_t QueryMemoryHeaps(iree_hal_allocator_t* BaseAllocator,
											iree_host_size_t Capacity,
											iree_hal_allocator_memory_heap_t* Heaps,
											iree_host_size_t* OutCount)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_hal_buffer_compatibility_t QueryBufferCompatibility(iree_hal_allocator_t* BaseAllocator,
																	iree_hal_buffer_params_t* Params,
																	iree_device_size_t* AllocationSize)
	{
		check(BaseAllocator);
		check(Params);
		check(AllocationSize);
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s allocationSize %lu"), StringCast<TCHAR>(__FUNCTION__).Get(), *AllocationSize);

		return IREE_HAL_BUFFER_COMPATIBILITY_IMPORTABLE | 
				IREE_HAL_BUFFER_COMPATIBILITY_EXPORTABLE |
				IREE_HAL_BUFFER_COMPATIBILITY_QUEUE_TRANSFER |
				IREE_HAL_BUFFER_COMPATIBILITY_QUEUE_DISPATCH;
	}

	static iree_status_t AllocateBuffer(iree_hal_allocator_t* BaseAllocator,
										const iree_hal_buffer_params_t* Params,
										iree_device_size_t AllocationSize,
										iree_hal_buffer_t** OutBuffer)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		FDeviceAllocator* Allocator = Cast(BaseAllocator);
		return BufferCreate(Allocator->HostAllocator, BaseAllocator, Params, AllocationSize, OutBuffer);
	}

	static void DeallocateBuffer(iree_hal_allocator_t* BaseAllocator,
											iree_hal_buffer_t* Buffer)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
	}

	static iree_status_t ImportBuffer(iree_hal_allocator_t* BaseAllocator,
										const iree_hal_buffer_params_t* Params,
										iree_hal_external_buffer_t* ExternalBuffer,
										iree_hal_buffer_release_callback_t ReleaseCallback,
										iree_hal_buffer_t** OutBuffer)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t ExportBuffer(iree_hal_allocator_t* BaseAllocator,
										iree_hal_buffer_t* Buffer,
										iree_hal_external_buffer_type_t RequestedType,
										iree_hal_external_buffer_flags_t RequestedFlags,
										iree_hal_external_buffer_t* OutExternalBuffer)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}
	
	static const iree_hal_allocator_vtable_t VTable;

	iree_hal_resource_t Resource;
	iree_allocator_t HostAllocator;
	FRDGBuilder* GraphBuilder = nullptr;
};

const iree_hal_allocator_vtable_t FDeviceAllocator::VTable =
{
	.destroy = FDeviceAllocator::Destroy,
	.host_allocator = FDeviceAllocator::GetHostAllocator,
	.trim = FDeviceAllocator::Trim,
	.query_statistics = FDeviceAllocator::QueryStatistics,
	.query_memory_heaps = FDeviceAllocator::QueryMemoryHeaps,
	.query_buffer_compatibility = FDeviceAllocator::QueryBufferCompatibility,
	.allocate_buffer = FDeviceAllocator::AllocateBuffer,
	.deallocate_buffer = FDeviceAllocator::DeallocateBuffer,
	.import_buffer = FDeviceAllocator::ImportBuffer,
	.export_buffer = FDeviceAllocator::ExportBuffer
};

} // namespace Private

iree_status_t DeviceAllocatorCreate(iree_allocator_t HostAllocator, iree_hal_allocator_t** OutDeviceAllocator)
{
	return Private::FDeviceAllocator::Create(HostAllocator, OutDeviceAllocator);
}

void DeviceAllocatorSetGraphBuilder(iree_hal_allocator_t* DeviceAllocator, FRDGBuilder& GraphBuilder)
{
	((Private::FDeviceAllocator*)DeviceAllocator)->SetGraphBuilder(GraphBuilder);
}

FRDGBuilder& DeviceAllocatorGetGraphBuilder(iree_hal_allocator_t* DeviceAllocator)
{
	return ((Private::FDeviceAllocator*)DeviceAllocator)->GetGraphBuilder();
}

void DeviceAllocatorResetGraphBuilder(iree_hal_allocator_t* DeviceAllocator)
{
	((Private::FDeviceAllocator*)DeviceAllocator)->ResetGraphBuilder();
}

} // UE::IREE

#endif // WITH_IREE_DRIVER_RDG