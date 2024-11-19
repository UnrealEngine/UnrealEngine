// Copyright Epic Games, Inc. All Rights Reserved.

#include "IREEDriverRDGExecutable.h"

#ifdef WITH_IREE_DRIVER_RDG

#include "IREEDriverRDGLog.h"

namespace UE::IREE::HAL::RDG
{

namespace Private
{

class FExecutable
{
public:
	static iree_status_t Create(iree_allocator_t HostAllocator, iree_hal_executable_t** OutExecutable)
	{
		check(OutExecutable);
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());

		FExecutable* Executable;
		IREE_RETURN_IF_ERROR(iree_allocator_malloc(HostAllocator, sizeof(*Executable), (void**)&Executable));
		iree_hal_resource_initialize((const void*)&FExecutable::VTable, &Executable->Resource);
		Executable->HostAllocator = HostAllocator;

		*OutExecutable = (iree_hal_executable_t*)Executable;
		return iree_ok_status();
	}
private:
	static FExecutable* Cast(iree_hal_executable_t* Executable)
	{
		checkf(iree_hal_resource_is(Executable, &FExecutable::VTable), TEXT("FExecutable: type does not match"));
		return (FExecutable*)Executable;
	}

	static void Destroy(iree_hal_executable_t* BaseExecutable)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		
		FExecutable* Executable = Cast(BaseExecutable);
		iree_allocator_free(Executable->HostAllocator, Executable);
	}

	inline static const iree_hal_executable_vtable_t VTable = []
	{
		iree_hal_executable_vtable_t Result =
		{
			.destroy = FExecutable::Destroy,
		};
		return Result;

	}();

private:
	iree_hal_resource_t Resource;
	iree_allocator_t HostAllocator;
};

} // namespace Private

iree_status_t ExecutableCreate(iree_allocator_t HostAllocator, iree_hal_executable_t** OutExecutable)
{
	return Private::FExecutable::Create(HostAllocator, OutExecutable);
}

} // UE::IREE

#endif // WITH_IREE_DRIVER_RDG