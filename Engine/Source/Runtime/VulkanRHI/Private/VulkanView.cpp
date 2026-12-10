// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VulkanRHIPrivate.h"
#include "VulkanBindlessDescriptorManager.h"
#include "VulkanDevice.h"
#include "VulkanLLM.h"
#include "VulkanContext.h"
#include "VulkanViewUtils.h"

uint32 FVulkanTextureViewDesc::GetHash() const
{
	uint32 Hash = 0;
	Hash = FCrc::TypeCrc32(ViewType, Hash);
	Hash = FCrc::TypeCrc32(AspectFlags, Hash);
	Hash = FCrc::TypeCrc32(UEFormat, Hash);
	Hash = FCrc::TypeCrc32(Format, Hash);
	Hash = FCrc::TypeCrc32(FirstMip, Hash);
	Hash = FCrc::TypeCrc32(NumMips, Hash);
	Hash = FCrc::TypeCrc32(ArraySliceIndex, Hash);
	Hash = FCrc::TypeCrc32(NumArraySlices, Hash);
	Hash = FCrc::TypeCrc32(bUseIdentitySwizzle, Hash);
	Hash = FCrc::TypeCrc32(ImageUsageFlags, Hash);
	Hash = FCrc::TypeCrc32(SamplerYcbcrConversion, Hash);
	return Hash;
}

FVulkanView::FVulkanView(FVulkanDevice& InDevice, ERHIDescriptorType InDescriptorType)
	: Device(InDevice)
{
	// Some views might not want bindless handles (like views used strictly for framebuffers)
	if (InDescriptorType != ERHIDescriptorType::Invalid)
	{
		BindlessHandle = Device.GetBindlessDescriptorManager()->AllocateDescriptor(InDescriptorType);
	}
}

FVulkanView::~FVulkanView()
{
	Invalidate();

	if (BindlessHandle.IsValid())
	{
		Device.GetDeferredDeletionQueue().EnqueueBindlessHandle(BindlessHandle);
		BindlessHandle = FRHIDescriptorHandle();
	}
}

void FVulkanView::Invalidate()
{
	// Carry forward its initialized state
	const bool bIsInitialized = IsInitialized();

	switch (GetViewType())
	{
	default: checkNoEntry(); [[fallthrough]];
	case EType::Null:
		break;

	case EType::TypedBuffer:
		if (Storage.Get<FTypedBufferView>().View != VK_NULL_HANDLE)
		{
			DEC_DWORD_STAT(STAT_VulkanNumBufferViews);
			Device.GetDeferredDeletionQueue().EnqueueResource(FVulkanDeferredDeletionQueue::EType::BufferView, Storage.Get<FTypedBufferView>().View);
		}
		break;

	case EType::Texture:
		DEC_DWORD_STAT(STAT_VulkanNumImageViews);
		Device.GetDeferredDeletionQueue().EnqueueResource(FVulkanDeferredDeletionQueue::EType::ImageView, Storage.Get<FTextureView>().View);
		break;

	case EType::StructuredBuffer:
		// Nothing to do
		break;

	case EType::AccelerationStructure:
		Device.GetDeferredDeletionQueue().EnqueueResource(FVulkanDeferredDeletionQueue::EType::AccelerationStructure, Storage.Get<FAccelerationStructureView>().Handle);
		break;
	}

	Storage.Emplace<FInvalidatedState>();
	Storage.Get<FInvalidatedState>().bInitialized = bIsInitialized;
}

void FVulkanView::InitAsTypedBufferView(const FVulkanContextArray& Contexts, FVulkanBuffer* Buffer, EPixelFormat UEFormat, uint32 InOffset, uint32 InSize)
{
	// We will need a deferred update if the descriptor was already in use
	const bool bImmediateUpdate = !IsInitialized();

	check(GetViewType() == EType::Null);
	Storage.Emplace<FTypedBufferView>();
	FTypedBufferView& TBV = Storage.Get<FTypedBufferView>();

	const VkBufferViewCreateInfo ViewInfo = UE::VulkanViewUtils::TranslateTypedBufferDesc(Device, Buffer, UEFormat, InOffset, InSize);

	TBV.Buffer = ViewInfo.buffer;
	TBV.Offset = ViewInfo.offset;
	TBV.Range = ViewInfo.range;
	TBV.Format = ViewInfo.format;

	// Volatile buffers get a new allocation on every lock, so descriptor sets keyed on their views would never be reused
	if (!Buffer->IsVolatile() && UseVulkanDescriptorCache())
	{
		TBV.ViewId = ++GVulkanBufferViewHandleIdCounter;
	}

	// Bindless descriptors are built from the buffer address, so the VkBufferView is only needed by non-bindless
	// pipelines (e.g. editor previews of non-bindless shader platforms) and is created on first use in that case.
	if (!Device.SupportsBindless())
	{
		CreateTypedBufferViewHandle(TBV);
	}

	Device.GetBindlessDescriptorManager()->UpdateDescriptor(Contexts, BindlessHandle, ViewInfo, bImmediateUpdate);
}

void FVulkanView::CreateTypedBufferViewHandle(FTypedBufferView& TBV)
{
	check(TBV.View == VK_NULL_HANDLE);
	const VkBufferViewCreateInfo ViewInfo = {
		.sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.buffer = TBV.Buffer,
		.format = TBV.Format,
		.offset = TBV.Offset,
		.range = TBV.Range

	};
	VERIFYVULKANRESULT(VulkanRHI::vkCreateBufferView(Device.GetHandle(), &ViewInfo, VULKAN_CPU_ALLOCATOR, &TBV.View));
	INC_DWORD_STAT(STAT_VulkanNumBufferViews);
}

// Lazy VkBufferView creation can race between parallel translation contexts binding the same view
static FCriticalSection GTypedBufferViewCreationCS;

const FVulkanView::FTypedBufferView& FVulkanView::GetOrCreateTypedBufferView()
{
	FTypedBufferView& TBV = Storage.Get<FTypedBufferView>();

	if (Device.SupportsBindless())
	{
		FScopeLock Lock(&GTypedBufferViewCreationCS);
		if (TBV.View == VK_NULL_HANDLE)
		{
			CreateTypedBufferViewHandle(TBV);
		}
	}

	checkSlow(TBV.View != VK_NULL_HANDLE);
	return TBV;
}

void FVulkanView::InitAsTextureView(const FVulkanContextArray& Contexts, VkImage InImage, const FVulkanTextureViewDesc& ViewDesc)
{
	// We will need a deferred update if the descriptor was already in use
	const bool bImmediateUpdate = !IsInitialized();

	check(GetViewType() == EType::Null);
	Storage.Emplace<FTextureView>();
	FTextureView& TV = Storage.Get<FTextureView>();

	LLM_SCOPE_VULKAN(ELLMTagVulkan::VulkanTextures);

	const UE::VulkanViewUtils::FImageViewCreateInfo CreateInfo(Device, InImage, ViewDesc);

	INC_DWORD_STAT(STAT_VulkanNumImageViews);
	VERIFYVULKANRESULT(VulkanRHI::vkCreateImageView(Device.GetHandle(), &CreateInfo.ViewInfo, VULKAN_CPU_ALLOCATOR, &TV.View));

	TV.Image = InImage;

	if (UseVulkanDescriptorCache())
	{
		TV.ViewId = ++GVulkanImageViewHandleIdCounter;
	}

	if (BindlessHandle.IsValid())
	{
		UE::VulkanViewUtils::WriteImageDescriptor(Device, Contexts, BindlessHandle, CreateInfo, TV.View, bImmediateUpdate);
	}
}

void FVulkanView::CreateTextureView(VkImage InImage, const FVulkanTextureViewDesc& ViewDesc)
{
	InitAsTextureView({}, InImage, ViewDesc);
}

void FVulkanView::UpdateTextureView(const FVulkanContextArray& Contexts, VkImage InImage, const FVulkanTextureViewDesc& ViewDesc)
{
	InitAsTextureView(Contexts, InImage, ViewDesc);
}

void FVulkanView::InitAsStructuredBufferView(const FVulkanContextArray& Contexts, FVulkanBuffer* Buffer, uint32 InOffset, uint32 InSize)
{
	// We will need a deferred update if the descriptor was already in use
	const bool bImmediateUpdate = !IsInitialized();

	check(GetViewType() == EType::Null);
	Storage.Emplace<FStructuredBufferView>();
	FStructuredBufferView& SBV = Storage.Get<FStructuredBufferView>();

	const uint32 TotalOffset = Buffer->GetOffset() + InOffset;

	SBV.Buffer = Buffer->GetHandle();
	SBV.HandleId = Buffer->GetCurrentAllocation().HandleId;
	SBV.Offset = TotalOffset;

	InSize = UE::VulkanViewUtils::GetStructuredBufferViewSize(Buffer, InSize);
	SBV.Size = InSize;

	Device.GetBindlessDescriptorManager()->UpdateDescriptor(Contexts, BindlessHandle, Buffer->GetHandle(), TotalOffset, InSize, bImmediateUpdate);
}

void FVulkanView::InitAsAccelerationStructureView(const FVulkanContextArray& Contexts, FVulkanBuffer* Buffer, uint32 Offset, uint32 Size)
{
	check(GetViewType() == EType::Null);
	Storage.Emplace<FAccelerationStructureView>();
	FAccelerationStructureView& ASV = Storage.Get<FAccelerationStructureView>();

	const VkAccelerationStructureCreateInfoKHR CreateInfo = {
		.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR,
		.pNext = nullptr,
		.createFlags = 0,
		.buffer = Buffer->GetHandle(),
		.offset = Buffer->GetOffset() + Offset,
		.size = Size,
		.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,
		.deviceAddress = 0
	};
	VERIFYVULKANRESULT(VulkanDynamicAPI::vkCreateAccelerationStructureKHR(Device.GetHandle(), &CreateInfo, VULKAN_CPU_ALLOCATOR, &ASV.Handle));

	if (Device.GetBindlessDescriptorManager()->UseDescriptorHeaps())
	{
		const VkAccelerationStructureDeviceAddressInfoKHR DeviceAddressInfo = {
			.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR,
			.pNext = nullptr,
			.accelerationStructure = ASV.Handle
		};

		const VkDeviceAddressRangeEXT DeviceAddressRange = {
			.address = VulkanDynamicAPI::vkGetAccelerationStructureDeviceAddressKHR(Device.GetHandle(), &DeviceAddressInfo),
			.size = 0
		};

		Device.GetBindlessDescriptorManager()->UpdateDescriptor(Contexts, BindlessHandle, DeviceAddressRange, true);
	}
	else
	{
		Device.GetBindlessDescriptorManager()->UpdateDescriptor(Contexts, BindlessHandle, ASV.Handle, true);
	}
}

//
// FVulkanViewableResource

void FVulkanViewableResource::AddRenameListener(FVulkanResourceRenameListener* InListener)
{
	check(!RenameListeners.Contains(InListener));
	RenameListeners.Add(InListener);
}

void FVulkanViewableResource::RemoveRenameListener(FVulkanResourceRenameListener* InListener)
{
	verify(RenameListeners.RemoveSingleSwap(InListener) == 1);
}

void FVulkanViewableResource::UpdateLinkedViews(const FVulkanContextArray& Contexts)
{
	for (FVulkanLinkedView* View = LinkedViews; View; View = View->Next())
	{
		View->UpdateView(Contexts);
	}

	for (FVulkanResourceRenameListener* Listener : RenameListeners)
	{
		Listener->ResourceRenamed(Contexts, this);
	}
}
