// Copyright Epic Games, Inc. All Rights Reserved.

#include "IREEDriverRDGExecutable.h"

#ifdef WITH_IREE_DRIVER_RDG

#include "IREEDriverRDGLog.h"
#include "NNERuntimeIREEShaderShared.h"
#include "Misc/FileHelper.h"
#include "Serialization/MemoryReader.h"

namespace UE::IREE::HAL::RDG
{

namespace Private
{

class FExecutable
{
public:
	static iree_status_t Create(iree_allocator_t HostAllocator, const FString& BasePath, const iree_hal_executable_params_t* ExecutableParams, iree_hal_executable_t** OutExecutable)
	{
		check(OutExecutable);
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());

		FExecutable* Executable;
		IREE_RETURN_IF_ERROR(iree_allocator_malloc(HostAllocator, sizeof(*Executable), (void**)&Executable));
		iree_hal_resource_initialize((const void*)&FExecutable::VTable, &Executable->Resource);
		Executable->HostAllocator = HostAllocator;

		{
			const FString ShaderMapFileNameNoExt = TEXT("module_add_dispatch_0_add_dispatch_0_generic_4_f32");
			const FString ShaderMapFileName = ShaderMapFileNameNoExt + TEXT(".ireeshadermap");
			const FString ShaderMapFullPath = FPaths::Combine(BasePath, ShaderMapFileName);

			TArray/*64*/<uint8> Data;
			FFileHelper::LoadFileToArray(Data, *ShaderMapFullPath);

			FMemoryReaderView Reader(Data, /*bIsPersitent =*/ true);

			TUniquePtr<FNNERuntimeIREEResource> KernelResource = MakeUnique<FNNERuntimeIREEResource>();
			KernelResource->SerializeShaderMap(Reader);

			Executable->KernelResource = MoveTemp(KernelResource);
		}

		*OutExecutable = (iree_hal_executable_t*)Executable;
		return iree_ok_status();
	}

	const FNNERuntimeIREEResource& GetResource() const
	{
		return *KernelResource;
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
	TUniquePtr<FNNERuntimeIREEResource> KernelResource;
};

} // namespace Private

iree_status_t ExecutableCreate(iree_allocator_t HostAllocator, const FString& BasePath, const iree_hal_executable_params_t* ExecutableParams, iree_hal_executable_t** OutExecutable)
{
	return Private::FExecutable::Create(HostAllocator, BasePath, ExecutableParams, OutExecutable);
}

const FNNERuntimeIREEResource& ExecutableGetResource(iree_hal_executable_t* Executable)
{
	return ((Private::FExecutable*)Executable)->GetResource();
}

} // UE::IREE

#endif // WITH_IREE_DRIVER_RDG