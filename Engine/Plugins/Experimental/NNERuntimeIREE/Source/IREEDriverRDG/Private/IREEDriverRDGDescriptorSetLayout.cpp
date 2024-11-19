// Copyright Epic Games, Inc. All Rights Reserved.

#include "IREEDriverRDGDescriptorSetLayout.h"

#ifdef WITH_IREE_DRIVER_RDG

#include "IREEDriverRDGLog.h"

namespace UE::IREE::HAL::RDG
{

namespace Private
{

class FDescriptorSetLayout
{
private:
	iree_hal_resource_t Resource;
	iree_allocator_t HostAllocator;
public:
	static iree_status_t Create(iree_allocator_t HostAllocator, iree_hal_descriptor_set_layout_t** OutDescriptorSetLayout)
	{
		check(OutDescriptorSetLayout);
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());

		FDescriptorSetLayout* DescriptorSetLayout;
		IREE_RETURN_IF_ERROR(iree_allocator_malloc(HostAllocator, sizeof(*DescriptorSetLayout), (void**)&DescriptorSetLayout));
		iree_hal_resource_initialize((const void*)&FDescriptorSetLayout::VTable, &DescriptorSetLayout->Resource);
		DescriptorSetLayout->HostAllocator = HostAllocator;

		*OutDescriptorSetLayout = (iree_hal_descriptor_set_layout_t*)DescriptorSetLayout;
		return iree_ok_status();
	}
private:
	static FDescriptorSetLayout* Cast(iree_hal_descriptor_set_layout_t* DescriptorSetLayout)
	{
		checkf(iree_hal_resource_is(DescriptorSetLayout, &FDescriptorSetLayout::VTable), TEXT("FDescriptorSetLayout: type does not match"));
		return (FDescriptorSetLayout*)DescriptorSetLayout;
	}

	static void Destroy(iree_hal_descriptor_set_layout_t* BaseDescriptorSetLayout)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		FDescriptorSetLayout* DescriptorSetLayout = Cast(BaseDescriptorSetLayout);
		iree_allocator_free(DescriptorSetLayout->HostAllocator, DescriptorSetLayout);
	}

	static const iree_hal_descriptor_set_layout_vtable_t VTable;
};

const iree_hal_descriptor_set_layout_vtable_t FDescriptorSetLayout::VTable =
{
	.destroy = FDescriptorSetLayout::Destroy,
};

} // namespace Private

iree_status_t DescriptorSetLayoutCreate(iree_allocator_t HostAllocator, iree_hal_descriptor_set_layout_t** OutDescriptorSetLayout)
{
	return Private::FDescriptorSetLayout::Create(HostAllocator, OutDescriptorSetLayout);
}

} // UE::IREE

#endif // WITH_IREE_DRIVER_RDG