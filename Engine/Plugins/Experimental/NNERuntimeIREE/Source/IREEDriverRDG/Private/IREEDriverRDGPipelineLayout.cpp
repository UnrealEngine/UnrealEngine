// Copyright Epic Games, Inc. All Rights Reserved.

#include "IREEDriverRDGPipelineLayout.h"

#ifdef WITH_IREE_DRIVER_RDG

#include "IREEDriverRDGLog.h"

namespace UE::IREE::HAL::RDG
{

namespace Private
{

class FPipelineLayout
{
private:
	iree_hal_resource_t Resource;
	iree_allocator_t HostAllocator;
public:
	static iree_status_t Create(iree_allocator_t HostAllocator, iree_hal_pipeline_layout_t** OutPipelineLayout)
	{
		check(OutPipelineLayout);
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());

		FPipelineLayout* PipelineLayout;
		IREE_RETURN_IF_ERROR(iree_allocator_malloc(HostAllocator, sizeof(*PipelineLayout), (void**)&PipelineLayout));
		iree_hal_resource_initialize((const void*)&FPipelineLayout::VTable, &PipelineLayout->Resource);
		PipelineLayout->HostAllocator = HostAllocator;

		*OutPipelineLayout = (iree_hal_pipeline_layout_t*)PipelineLayout;
		return iree_ok_status();
	}
private:
	static FPipelineLayout* Cast(iree_hal_pipeline_layout_t* PipelineLayout)
	{
		checkf(iree_hal_resource_is(PipelineLayout, &FPipelineLayout::VTable), TEXT("FPipelineLayout: type does not match"));
		return (FPipelineLayout*)PipelineLayout;
	}

	static void Destroy(iree_hal_pipeline_layout_t* BasePipelineLayout)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		FPipelineLayout* PipelineLayout = Cast(BasePipelineLayout);
		iree_allocator_free(PipelineLayout->HostAllocator, PipelineLayout);
	}

	static const iree_hal_pipeline_layout_vtable_t VTable;
};

const iree_hal_pipeline_layout_vtable_t FPipelineLayout::VTable = 
{
	.destroy = FPipelineLayout::Destroy,
};

} // namespace Private

iree_status_t PipelineLayoutCreate(iree_allocator_t HostAllocator, iree_hal_pipeline_layout_t** OutPipelineLayout)
{
	return Private::FPipelineLayout::Create(HostAllocator, OutPipelineLayout);
}

} // UE::IREE

#endif // WITH_IREE_DRIVER_RDG