// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VulkanDescriptorRange.h"

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING

#include "VulkanRHIPrivate.h"
#include "VulkanBindlessDescriptorManager.h"
#include "VulkanContext.h"
#include "VulkanDevice.h"
#include "VulkanLLM.h"
#include "VulkanViewUtils.h"

FVulkanDescriptorRange::FVulkanDescriptorRange()
	: FRHIDescriptorRange(FRHIDescriptorRangeDesc(), {})
	, Allocation(0, 0)
{
}

FVulkanDescriptorRange::FVulkanDescriptorRange(FVulkanDevice& InDevice, const FRHIDescriptorRangeDesc& InDesc, TConstArrayView<FRHIDescriptorResource> InResources, FRHIDescriptorAllocation InAllocation)
	: FRHIDescriptorRange(InDesc, InResources)
	, Device(&InDevice)
	, Allocation(InAllocation)
{
	SlotImageViews.SetNumZeroed(InDesc.Count);

	SlotListeners.Reserve(InDesc.Count);
	for (int32 Index = 0; Index < int32(InDesc.Count); Index++)
	{
		SlotListeners.Emplace(this, Index);
	}
}

FVulkanDescriptorRange::~FVulkanDescriptorRange()
{
	for (int32 Index = 0; Index < SlotListeners.Num(); Index++)
	{
		if (FVulkanViewableResource* Resource = GetSlotResource(Index))
		{
			Resource->RemoveRenameListener(&SlotListeners[Index]);
		}
	}

	for (VkImageView ImageView : SlotImageViews)
	{
		if (ImageView != VK_NULL_HANDLE)
		{
			DEC_DWORD_STAT(STAT_VulkanNumImageViews);
			Device->GetDeferredDeletionQueue().EnqueueResource(FVulkanDeferredDeletionQueue::EType::ImageView, ImageView);
		}
	}

	if (Allocation.Count > 0)
	{
		Device->GetDeferredDeletionQueue().EnqueueFunc([Allocation = Allocation, TypeMask = GetDesc().TypeMask](FVulkanDevice& InDevice)
		{
			InDevice.GetBindlessDescriptorManager()->FreeDescriptors(Allocation, TypeMask);
		});
	}
}

FRHIDescriptorRangeShaderData FVulkanDescriptorRange::GetShaderData() const
{
	FRHIDescriptorRangeShaderData ShaderData{};
	ShaderData.StartIndex = Allocation.StartIndex;
	ShaderData.Count = Allocation.Count;
	return ShaderData;
}

FVulkanViewableResource* FVulkanDescriptorRange::GetSlotResource(int32 Index) const
{
	FRHIViewableResource* Resource = Resources[Index].GetReference();
	if (!Resource)
	{
		return nullptr;
	}

	if (ViewDescs[Index].IsBuffer())
	{
		return ResourceCast(static_cast<FRHIBuffer*>(Resource));
	}
	return ResourceCast(static_cast<FRHITexture*>(Resource));
}

void FVulkanDescriptorRange::WriteSlotDescriptor(int32 Index, const FVulkanContextArray& Contexts, bool bImmediateUpdate)
{
	FVulkanBindlessDescriptorManager* BindlessDescriptorManager = Device->GetBindlessDescriptorManager();
	const uint32 HeapIndex = Allocation.StartIndex + Index;

	VkImageView& ImageView = SlotImageViews[Index];
	if (ImageView != VK_NULL_HANDLE)
	{
		DEC_DWORD_STAT(STAT_VulkanNumImageViews);
		Device->GetDeferredDeletionQueue().EnqueueResource(FVulkanDeferredDeletionQueue::EType::ImageView, ImageView);
		ImageView = VK_NULL_HANDLE;
	}

	FRHIViewableResource* Resource = Resources[Index].GetReference();
	const FRHIViewDesc& ViewDesc = ViewDescs[Index];

	if (Resource && ViewDesc.IsBuffer())
	{
		FVulkanBuffer* Buffer = ResourceCast(static_cast<FRHIBuffer*>(Resource));
		const FRHIViewDesc::FBuffer::FViewInfo Info = ViewDesc.IsSRV()
			? static_cast<FRHIViewDesc::FBuffer::FViewInfo>(ViewDesc.Buffer.SRV.GetViewInfo(Buffer))
			: static_cast<FRHIViewDesc::FBuffer::FViewInfo>(ViewDesc.Buffer.UAV.GetViewInfo(Buffer));

		if (!Info.bNullView)
		{
			const FRHIDescriptorHandle Handle(ViewDesc.IsSRV() ? UE::VulkanViewUtils::GetSRVDescriptorType(ViewDesc) : UE::VulkanViewUtils::GetUAVDescriptorType(ViewDesc), HeapIndex);

			switch (Info.BufferType)
			{
			case FRHIViewDesc::EBufferType::Raw:
			case FRHIViewDesc::EBufferType::Structured:
			{
				const uint32 Size = UE::VulkanViewUtils::GetStructuredBufferViewSize(Buffer, Info.SizeInBytes);
				BindlessDescriptorManager->UpdateDescriptor(Contexts, Handle, Buffer->GetHandle(), Buffer->GetOffset() + Info.OffsetInBytes, Size, bImmediateUpdate);
				return;
			}

			case FRHIViewDesc::EBufferType::Typed:
			{
				const VkBufferViewCreateInfo ViewInfo = UE::VulkanViewUtils::TranslateTypedBufferDesc(*Device, Buffer, Info.Format, Info.OffsetInBytes, Info.SizeInBytes);
				BindlessDescriptorManager->UpdateDescriptor(Contexts, Handle, ViewInfo, bImmediateUpdate);
				return;
			}

			default:
				checkNoEntry();
				break;
			}
		}
	}
	else if (Resource)
	{
		LLM_SCOPE_VULKAN(ELLMTagVulkan::VulkanTextures);

		FVulkanTexture* Texture = ResourceCast(static_cast<FRHITexture*>(Resource));
		const FVulkanTextureViewDesc VulkanViewDesc = ViewDesc.IsSRV()
			? UE::VulkanViewUtils::TranslateDesc(Texture, ViewDesc.Texture.SRV.GetViewInfo(Texture))
			: UE::VulkanViewUtils::TranslateDesc(Texture, ViewDesc.Texture.UAV.GetViewInfo(Texture));
		const UE::VulkanViewUtils::FImageViewCreateInfo CreateInfo(*Device, Texture->Image, VulkanViewDesc);

		if (BindlessDescriptorManager->UseDescriptorBuffers())
		{
			INC_DWORD_STAT(STAT_VulkanNumImageViews);
			VERIFYVULKANRESULT(VulkanRHI::vkCreateImageView(Device->GetHandle(), &CreateInfo.ViewInfo, VULKAN_CPU_ALLOCATOR, &ImageView));
		}

		const FRHIDescriptorHandle Handle(ViewDesc.IsSRV() ? UE::VulkanViewUtils::GetSRVDescriptorType(ViewDesc) : UE::VulkanViewUtils::GetUAVDescriptorType(ViewDesc), HeapIndex);
		UE::VulkanViewUtils::WriteImageDescriptor(*Device, Contexts, Handle, CreateInfo, ImageView, bImmediateUpdate);
		return;
	}

	// Empty slots are cleared so they never keep a descriptor for a resource the range no longer references.
	BindlessDescriptorManager->ClearDescriptor(Contexts, FRHIDescriptorHandle(ERHIDescriptorType::TextureSRV, HeapIndex), bImmediateUpdate);
}

void FVulkanDescriptorRange::InitializeDescriptors()
{
	for (int32 Index = 0; Index < SlotListeners.Num(); Index++)
	{
		if (FVulkanViewableResource* Resource = GetSlotResource(Index))
		{
			Resource->AddRenameListener(&SlotListeners[Index]);
		}

		WriteSlotDescriptor(Index, {}, true);
	}
}

void FVulkanDescriptorRange::UpdateResources(const FVulkanContextArray& Contexts, uint32 FirstResourceIndex, TConstArrayView<FRHIDescriptorResource> NewResources)
{
	const int32 NumResources = FMath::Min<int32>(NewResources.Num(), SlotListeners.Num() - int32(FirstResourceIndex));

	for (int32 Offset = 0; Offset < NumResources; Offset++)
	{
		const int32 Index = int32(FirstResourceIndex) + Offset;
		const FRHIDescriptorResource& NewResource = NewResources[Offset];

		if (GetResource(Index) == NewResource)
		{
			continue;
		}

		if (FVulkanViewableResource* OldResource = GetSlotResource(Index))
		{
			OldResource->RemoveRenameListener(&SlotListeners[Index]);
		}

		UpdateResource(Index, NewResource);

		if (FVulkanViewableResource* Resource = GetSlotResource(Index))
		{
			Resource->AddRenameListener(&SlotListeners[Index]);
		}

		WriteSlotDescriptor(Index, Contexts, false);
	}
}

FDescriptorRangeRHIRef FVulkanDynamicRHI::RHICreateDescriptorRange(FRHICommandListBase& RHICmdList, const FRHIDescriptorRangeDesc& Desc, TConstArrayView<FRHIDescriptorResource> InitialResources)
{
	TOptional<FRHIDescriptorAllocation> Allocation = Device->GetBindlessDescriptorManager()->AllocateDescriptors(Desc.TypeMask, Desc.Count);
	if (!Allocation)
	{
		return new FVulkanDescriptorRange();
	}

	FVulkanDescriptorRange* DescriptorRange = new FVulkanDescriptorRange(*Device, Desc, InitialResources.Left(Desc.Count), *Allocation);

	// Resources are renamed on the RHI timeline, so descriptor writes and listener registration must happen there too.
	RHICmdList.EnqueueLambda(FRHICommandListBase::EThreadFence::Enabled, TEXT("RHICreateDescriptorRange"),
		[DescriptorRange = TRefCountPtr<FVulkanDescriptorRange>(DescriptorRange)](FRHICommandListBase&)
		{
			DescriptorRange->InitializeDescriptors();
		});

	return DescriptorRange;
}

void FVulkanDynamicRHI::RHIUpdateDescriptorRange(FRHICommandListBase& RHICmdList, FRHIDescriptorRange* InDescriptorRange, uint32 FirstResourceIndex, TConstArrayView<FRHIDescriptorResource> InNewResources)
{
	FVulkanDescriptorRange* DescriptorRange = ResourceCast(InDescriptorRange);

	if (FirstResourceIndex < DescriptorRange->GetDesc().Count)
	{
		TConstArrayView<FRHIDescriptorResource> NewResources = InNewResources.Left(DescriptorRange->GetDesc().Count - FirstResourceIndex);
		TConstArrayView<FRHIDescriptorResource> NewResourcesCmd = RHICmdList.IsTopOfPipe() ? RHICmdList.AllocArray(NewResources) : NewResources;

		RHICmdList.EnqueueLambdaMultiPipe(GetEnabledRHIPipelines(), FRHICommandListBase::EThreadFence::Enabled, TEXT("RHIUpdateDescriptorRange"),
			[DescriptorRange = TRefCountPtr<FVulkanDescriptorRange>(DescriptorRange), FirstResourceIndex, NewResources = MoveTemp(NewResourcesCmd)](const FVulkanContextArray& Contexts)
			{
				DescriptorRange->UpdateResources(Contexts, FirstResourceIndex, NewResources);
			});
	}
}

#endif // PLATFORM_SUPPORTS_BINDLESS_RENDERING
