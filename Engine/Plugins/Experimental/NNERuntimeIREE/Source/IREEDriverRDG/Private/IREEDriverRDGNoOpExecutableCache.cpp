// Copyright Epic Games, Inc. All Rights Reserved.

#include "IREEDriverRDGNoOpExecutableCache.h"

#ifdef WITH_IREE_DRIVER_RDG

#include "IREEDriverRDGExecutable.h"
#include "IREEDriverRDGLog.h"

namespace UE::IREE::HAL::RDG
{

namespace Private
{

class FNoOpExecutableCache
{
public:
	static iree_status_t Create(iree_allocator_t HostAllocator, iree_hal_executable_cache_t** OutExecutableCache)
	{
		check(OutExecutableCache);
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());

		FNoOpExecutableCache* ExecutableCache;
		IREE_RETURN_IF_ERROR(iree_allocator_malloc(HostAllocator, sizeof(*ExecutableCache), (void**)&ExecutableCache));
		iree_hal_resource_initialize((const void*)&FNoOpExecutableCache::VTable, &ExecutableCache->Resource);
		ExecutableCache->HostAllocator = HostAllocator;

		*OutExecutableCache = (iree_hal_executable_cache_t*)ExecutableCache;
		return iree_ok_status();
	}
private:
	static FNoOpExecutableCache* Cast(iree_hal_executable_cache_t* ExecutableCache)
	{
		checkf(iree_hal_resource_is(ExecutableCache, &FNoOpExecutableCache::VTable), TEXT("FNoOpExecutableCache: type does not match"));
		return (FNoOpExecutableCache*)ExecutableCache;
	}

	static void Destroy(iree_hal_executable_cache_t* BaseExecutableCache)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());

		FNoOpExecutableCache* ExecutableCache = Cast(BaseExecutableCache);
		iree_allocator_free(ExecutableCache->HostAllocator, ExecutableCache);
	}

	static bool CanPrepareFormat(iree_hal_executable_cache_t* BaseExecutableCache, iree_hal_executable_caching_mode_t CachingMode, iree_string_view_t ExecutableFormat) 
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s format: %*.hs"), StringCast<TCHAR>(__FUNCTION__).Get(), (int)ExecutableFormat.size, ExecutableFormat.data);
		return true;
	}

	static iree_status_t PrepareExecutable(iree_hal_executable_cache_t* BaseExecutableCache, const iree_hal_executable_params_t* ExecutableParams, iree_hal_executable_t** OutExecutable) 
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());

		return ExecutableCreate(Cast(BaseExecutableCache)->HostAllocator, OutExecutable);
	}

	static const iree_hal_executable_cache_vtable_t VTable;

	iree_hal_resource_t Resource;
	iree_allocator_t HostAllocator;
};

const iree_hal_executable_cache_vtable_t FNoOpExecutableCache::VTable = 
{
	.destroy = FNoOpExecutableCache::Destroy,
	.can_prepare_format = FNoOpExecutableCache::CanPrepareFormat,
	.prepare_executable = FNoOpExecutableCache::PrepareExecutable
};

} // namespace Private

iree_status_t NoOpExecutableCacheCreate(iree_allocator_t HostAllocator, iree_hal_executable_cache_t** OutExecutableCache)
{
	return Private::FNoOpExecutableCache::Create(HostAllocator, OutExecutableCache);
}

} // UE::IREE

#endif // WITH_IREE_DRIVER_RDG