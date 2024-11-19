// Copyright Epic Games, Inc. All Rights Reserved.

#include "IREEDriverRDGBuffer.h"

#ifdef WITH_IREE_DRIVER_RDG

#include "RenderGraphUtils.h"
#include "IREEDriverRDGLog.h"

namespace UE::IREE::HAL::RDG
{

namespace Private
{

iree_hal_memory_type_bits_t GetIREEMemoryTypeFromBufferUsage(EBufferUsageFlags Usage)
{
	//TODO: implement propperly
	return IREE_HAL_MEMORY_TYPE_DEVICE_LOCAL;
}

iree_hal_memory_access_bits_t GetIREEMemoryAccessFromBufferUsage(EBufferUsageFlags Usage)
{
	//TODO: implement propperly
	return IREE_HAL_MEMORY_ACCESS_ALL;
}

iree_hal_buffer_usage_bits_t GetIREEBufferUsageFromBufferUsage(EBufferUsageFlags Usage)
{
	//TODO: implement propperly
	return static_cast<iree_hal_buffer_usage_bits_t>(IREE_HAL_BUFFER_USAGE_TRANSFER | IREE_HAL_BUFFER_USAGE_DISPATCH_STORAGE);
}

class FBuffer
{
public:
	static iree_status_t Create(iree_allocator_t HostAllocator, iree_hal_allocator_t* DeviceAllocator, const iree_hal_buffer_params_t* Params, iree_device_size_t AllocationSize, iree_hal_buffer_t** OutBuffer)
	{
		check(DeviceAllocator);
		check(Params);
		check(OutBuffer);
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());

		FBuffer* Buffer;
		IREE_RETURN_IF_ERROR(iree_allocator_malloc(HostAllocator, sizeof(*Buffer), (void**)&Buffer));
		iree_hal_buffer_initialize(HostAllocator, DeviceAllocator, &Buffer->Base, AllocationSize,
									0, AllocationSize, Params->type, Params->access, Params->usage,
									&FBuffer::VTable, &Buffer->Base);

		FRDGBuilder& GraphBuilder = DeviceAllocatorGetGraphBuilder(DeviceAllocator); // TODO

		FRDGBufferDesc BufferDesc = FRDGBufferDesc::CreateBufferDesc(1, AllocationSize); // TODO type, flags, usage, access, alignment etc.
		Buffer->Buffer = GraphBuilder.CreateBuffer(BufferDesc, TEXT("IREE::HAL::RDG::BufferCreate"));

		*OutBuffer = (iree_hal_buffer_t*)Buffer;
		return iree_ok_status();
	}

	static iree_status_t BufferWrap(iree_allocator_t HostAllocator, iree_hal_allocator_t* DeviceAllocator, FRDGBufferRef RDGBuffer, iree_hal_buffer_t** OutBuffer)
	{
		check(DeviceAllocator);
		check(RDGBuffer);
		check(OutBuffer);
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());

		FBuffer* Buffer;
		IREE_RETURN_IF_ERROR(iree_allocator_malloc(HostAllocator, sizeof(*Buffer), (void**)&Buffer));
		
		FRDGBufferDesc Desc = RDGBuffer->Desc;
		iree_hal_buffer_initialize(HostAllocator, DeviceAllocator, &Buffer->Base, Desc.GetSize(), 0, Desc.GetSize(), GetIREEMemoryTypeFromBufferUsage(Desc.Usage), GetIREEMemoryAccessFromBufferUsage(Desc.Usage), GetIREEBufferUsageFromBufferUsage(Desc.Usage), &FBuffer::VTable, &Buffer->Base);
		Buffer->Buffer = RDGBuffer;

		*OutBuffer = (iree_hal_buffer_t*)Buffer;
		
		return iree_ok_status();
	}

	FRDGBufferRef GetRDGBufferHandle()
	{
		return Buffer;
	}

private:
	static FBuffer* Cast(const iree_hal_buffer_t* Buffer)
	{
		checkf(iree_hal_resource_is(Buffer, &FBuffer::VTable), TEXT("FBuffer: type does not match"));
		return (FBuffer*)Buffer;
	}

	static void Recycle(iree_hal_buffer_t *BaseBuffer)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return;
	}

	static void Destroy(iree_hal_buffer_t *BaseBuffer)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		FBuffer* Buffer = Cast(BaseBuffer);
		iree_allocator_free(Buffer->Base.host_allocator, Buffer);
	}

	static iree_status_t MapRange(iree_hal_buffer_t *BaseBuffer,
									iree_hal_mapping_mode_t MappingMode,
									iree_hal_memory_access_t MemoryAccess,
									iree_device_size_t LocalByteOffset,
									iree_device_size_t LocalByteLength,
									iree_hal_buffer_mapping_t* Mapping)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t UnmapRange(iree_hal_buffer_t *BaseBuffer,
									iree_device_size_t LocalByteOffset,
									iree_device_size_t LocalByteLength,
									iree_hal_buffer_mapping_t* Mapping)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t InvalidateRange(iree_hal_buffer_t *BaseBuffer,
											iree_device_size_t LocalByteOffset,
											iree_device_size_t LocalByteLength)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t FlushRange(iree_hal_buffer_t *BaseBuffer,
									iree_device_size_t LocalByteOffset,
									iree_device_size_t LocalByteLength)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static const iree_hal_buffer_vtable_t VTable;

	iree_hal_buffer_t Base;
	FRDGBufferRef Buffer;
};

const iree_hal_buffer_vtable_t FBuffer::VTable =
{
	.recycle = FBuffer::Recycle,
	.destroy = FBuffer::Destroy,
	.map_range = FBuffer::MapRange,
	.unmap_range = FBuffer::UnmapRange,
	.invalidate_range = FBuffer::InvalidateRange,
	.flush_range = FBuffer::FlushRange
};

} // namespace Private

iree_status_t BufferWrap(iree_allocator_t HostAllocator, iree_hal_allocator_t* DeviceAllocator, FRDGBufferRef RDGBuffer, iree_hal_buffer_t** OutBuffer)
{
	return Private::FBuffer::BufferWrap(HostAllocator, DeviceAllocator, RDGBuffer, OutBuffer);
}

iree_status_t BufferCreate(iree_allocator_t HostAllocator, iree_hal_allocator_t* DeviceAllocator, const iree_hal_buffer_params_t* Params, iree_device_size_t AllocationSize, iree_hal_buffer_t** OutBuffer)
{
	return Private::FBuffer::Create(HostAllocator, DeviceAllocator, Params, AllocationSize, OutBuffer);
}

FRDGBufferRef BufferHandle(iree_hal_buffer_t* Buffer)
{
	return Buffer ? ((Private::FBuffer*)Buffer)->GetRDGBufferHandle() : nullptr;
}

} // UE::IREE

#endif // WITH_IREE_DRIVER_RDG