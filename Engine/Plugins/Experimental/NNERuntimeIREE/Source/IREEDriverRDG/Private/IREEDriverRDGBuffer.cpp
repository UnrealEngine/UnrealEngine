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
	static iree_status_t BufferWrap(iree_allocator_t HostAllocator, iree_hal_allocator_t* DeviceAllocator, const TRefCountPtr<FRDGPooledBuffer>& PooledBuffer, iree_hal_buffer_release_callback_t UserReleaseCallback, iree_hal_buffer_t** OutBuffer)
	{
		check(DeviceAllocator);
		check(PooledBuffer.IsValid());
		check(OutBuffer);
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s PooledBuffer Size %d"), StringCast<TCHAR>(__FUNCTION__).Get(), PooledBuffer->Desc.GetSize());

		FBuffer* Buffer;
		IREE_RETURN_IF_ERROR(iree_allocator_malloc(HostAllocator, sizeof(*Buffer), (void**)&Buffer));
		
		FRDGBufferDesc Desc = PooledBuffer->Desc;
		iree_hal_buffer_initialize(HostAllocator, DeviceAllocator, &Buffer->Base, Desc.GetSize(), 0, Desc.GetSize(), GetIREEMemoryTypeFromBufferUsage(Desc.Usage), GetIREEMemoryAccessFromBufferUsage(Desc.Usage), GetIREEBufferUsageFromBufferUsage(Desc.Usage), &FBuffer::VTable, &Buffer->Base);
		
		Buffer->PooledBuffer = PooledBuffer;
		Buffer->UserReleaseCallback = UserReleaseCallback;

		check(Buffer->Invariant());

		*OutBuffer = (iree_hal_buffer_t*)Buffer;

		UE_LOG(LogIREEDriverRDG, Display, TEXT("-> Created iree_hal_buffer 0x%x"), *OutBuffer);
		
		return iree_ok_status();
	}

	static iree_status_t BufferWrap(iree_allocator_t HostAllocator, iree_hal_allocator_t* DeviceAllocator, FRDGBuilder* GraphBuilder, FRDGBufferRef RDGBuffer, iree_hal_buffer_release_callback_t UserReleaseCallback, iree_hal_buffer_t** OutBuffer)
	{
		check(DeviceAllocator);
		check(GraphBuilder);
		check(RDGBuffer);
		check(OutBuffer);
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s RDGBuffer Size %d"), StringCast<TCHAR>(__FUNCTION__).Get(), RDGBuffer->Desc.GetSize());

		FBuffer* Buffer;
		IREE_RETURN_IF_ERROR(iree_allocator_malloc(HostAllocator, sizeof(*Buffer), (void**)&Buffer));
		
		FRDGBufferDesc Desc = RDGBuffer->Desc;
		iree_hal_buffer_initialize(HostAllocator, DeviceAllocator, &Buffer->Base, Desc.GetSize(), 0, Desc.GetSize(), GetIREEMemoryTypeFromBufferUsage(Desc.Usage), GetIREEMemoryAccessFromBufferUsage(Desc.Usage), GetIREEBufferUsageFromBufferUsage(Desc.Usage), &FBuffer::VTable, &Buffer->Base);
		
		Buffer->GraphBuilder = GraphBuilder;
		Buffer->RDGBuffer = RDGBuffer;

		Buffer->UserReleaseCallback = UserReleaseCallback;

		check(Buffer->Invariant());

		*OutBuffer = (iree_hal_buffer_t*)Buffer;

		UE_LOG(LogIREEDriverRDG, Display, TEXT("-> Created iree_hal_buffer 0x%x"), *OutBuffer);
		
		return iree_ok_status();
	}

	static bool IsTransient(iree_hal_buffer_t* BaseBuffer)
	{
		return Cast(BaseBuffer)->RDGBuffer != nullptr;
	}

	static const TRefCountPtr<FRDGPooledBuffer>& GetPooledBuffer(iree_hal_buffer_t* BaseBuffer)
	{
		return Cast(BaseBuffer)->PooledBuffer;
	}

	static FRDGBufferRef GetRDGBuffer(iree_hal_buffer_t* BaseBuffer, FRDGBuilder* GraphBuilder)
	{
		check(GraphBuilder);

		FBuffer* Buffer = Cast(BaseBuffer);

		if (Buffer->RDGBuffer)
		{
			check(Buffer->GraphBuilder == GraphBuilder); // TODO create status
			return Buffer->RDGBuffer;
		}
		{
			return GraphBuilder->RegisterExternalBuffer(Buffer->PooledBuffer);
		}
	}

private:
	static FBuffer* Cast(const iree_hal_buffer_t* BaseBuffer)
	{
		checkf(iree_hal_resource_is(BaseBuffer, &FBuffer::VTable), TEXT("FBuffer: type does not match"));

		FBuffer* Buffer = (FBuffer*)BaseBuffer;
		check(Buffer->Invariant());

		return Buffer;
	}

	static void Recycle(iree_hal_buffer_t *BaseBuffer)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s Buffer 0x%x %s Size %d"), StringCast<TCHAR>(__FUNCTION__).Get(), BaseBuffer, (IsTransient(BaseBuffer) ? TEXT("RDGBuffer") : TEXT("PooledBuffer")), BaseBuffer->allocation_size);

		iree_hal_buffer_recycle(BaseBuffer);
	}

	static void Destroy(iree_hal_buffer_t *BaseBuffer)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s Buffer 0x%x %s Size %d"), StringCast<TCHAR>(__FUNCTION__).Get(), BaseBuffer, (IsTransient(BaseBuffer) ? TEXT("RDGBuffer") : TEXT("PooledBuffer")), BaseBuffer->allocation_size);
		FBuffer* Buffer = Cast(BaseBuffer);

		if (Buffer->UserReleaseCallback.fn)
		{
			Buffer->UserReleaseCallback.fn(Buffer->UserReleaseCallback.user_data, &Buffer->Base);
		}

		if (IsTransient(BaseBuffer))
		{
			Buffer->RDGBuffer = FRDGBufferRef{};
			Buffer->GraphBuilder = nullptr;
		}
		else
		{
			Buffer->PooledBuffer->Release();
		}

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

	bool Invariant()
	{
		bool bExclusive = PooledBuffer.IsValid() == (GraphBuilder == nullptr);
		bool bConsistent = (GraphBuilder == nullptr) == (RDGBuffer == nullptr);
		return bExclusive && bConsistent;
	}

	static const iree_hal_buffer_vtable_t VTable;

	iree_hal_buffer_t Base;
	TRefCountPtr<FRDGPooledBuffer> PooledBuffer;

	FRDGBuilder* GraphBuilder = nullptr;
	FRDGBufferRef RDGBuffer = nullptr;

	iree_hal_buffer_release_callback_t UserReleaseCallback;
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

iree_status_t BufferWrap(iree_allocator_t HostAllocator, iree_hal_allocator_t* DeviceAllocator, const TRefCountPtr<FRDGPooledBuffer>& PooledBuffer, iree_hal_buffer_release_callback_t UserReleaseCallback, iree_hal_buffer_t** OutBuffer)
{
	return Private::FBuffer::BufferWrap(HostAllocator, DeviceAllocator, PooledBuffer, UserReleaseCallback, OutBuffer);
}

iree_status_t BufferWrapRDG(iree_allocator_t HostAllocator, iree_hal_allocator_t* DeviceAllocator, FRDGBuilder* GraphBuilder, FRDGBufferRef RDGBuffer, iree_hal_buffer_release_callback_t UserReleaseCallback, iree_hal_buffer_t** OutBuffer)
{
	return Private::FBuffer::BufferWrap(HostAllocator, DeviceAllocator, GraphBuilder, RDGBuffer, UserReleaseCallback, OutBuffer);
}

bool BufferIsTransient(iree_hal_buffer_t* Buffer)
{
	return Private::FBuffer::IsTransient(Buffer);
}

const TRefCountPtr<FRDGPooledBuffer>& BufferPooledBufferHandle(iree_hal_buffer_t* Buffer)
{
	return Private::FBuffer::GetPooledBuffer(Buffer);
}

FRDGBufferRef BufferRDGBuffer(iree_hal_buffer_t* Buffer, FRDGBuilder* GraphBuilder)
{
	return Private::FBuffer::GetRDGBuffer(Buffer, GraphBuilder);
}

} // UE::IREE

#endif // WITH_IREE_DRIVER_RDG