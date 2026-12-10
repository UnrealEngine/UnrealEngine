// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "D3D12DescriptorRange.h"

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING

#include "D3D12RHIPrivate.h"
#include "D3D12Adapter.h"
#include "D3D12View.h"
#include "D3D12ViewUtils.h"

FD3D12DescriptorRange::FD3D12DescriptorRange(FD3D12Device* InParent)
	: FRHIDescriptorRange(FRHIDescriptorRangeDesc(), {})
	, FD3D12DeviceChild(InParent)
	, Allocation(0, 0)
{
}

FD3D12DescriptorRange::FD3D12DescriptorRange(FD3D12Device* InParent, const FRHIDescriptorRangeDesc& InDesc, TConstArrayView<FRHIDescriptorResource> InResources, FRHIDescriptorAllocation InAllocation, bool bInFirstLinkedObject)
	: FRHIDescriptorRange(InDesc, InResources)
	, FD3D12DeviceChild(InParent)
	, Allocation(InAllocation)
	, ScratchDescriptor(InParent->GetOfflineDescriptorManager(ERHIDescriptorHeapType::Standard).AllocateHeapSlot())
	, bFirstLinkedObject(bInFirstLinkedObject)
{
	ShaderResources.SetNumZeroed(InDesc.Count);

	SlotListeners.Reserve(InDesc.Count);
	for (int32 Index = 0; Index < int32(InDesc.Count); Index++)
	{
		SlotListeners.Emplace(this, Index);
	}
}

FD3D12DescriptorRange::~FD3D12DescriptorRange()
{
	for (int32 Index = 0; Index < ShaderResources.Num(); Index++)
	{
		if (ShaderResources[Index])
		{
			ShaderResources[Index]->RemoveRenameListener(&SlotListeners[Index]);
		}
	}

	if (ScratchDescriptor)
	{
		GetParentDevice()->GetOfflineDescriptorManager(ERHIDescriptorHeapType::Standard).FreeHeapSlot(ScratchDescriptor);
	}

	if (Allocation.Count > 0 && bFirstLinkedObject)
	{
		FD3D12DynamicRHI::GetD3DRHI()->DeferredDelete(Allocation, GetDesc().TypeMask, GetParentDevice());
	}
}

FRHIDescriptorRangeShaderData FD3D12DescriptorRange::GetShaderData() const
{
	FRHIDescriptorRangeShaderData ShaderData{};
	ShaderData.StartIndex = Allocation.StartIndex;
	ShaderData.Count = Allocation.Count;
	return ShaderData;
}

FRHIViewableResource* FD3D12DescriptorRange::GetSlotDeviceResource(int32 Index) const
{
	FRHIViewableResource* Resource = Resources[Index].GetReference();
	if (!Resource)
	{
		return nullptr;
	}

	const uint32 GpuIndex = GetParentDevice()->GetGPUIndex();
	if (ViewDescs[Index].IsBuffer())
	{
		return FD3D12DynamicRHI::ResourceCast(static_cast<FRHIBuffer*>(Resource), GpuIndex);
	}
	return FD3D12DynamicRHI::ResourceCast(static_cast<FRHITexture*>(Resource), GpuIndex);
}

void FD3D12DescriptorRange::UpdateSlotShaderResource(int32 Index)
{
	FRHIViewableResource* DeviceResource = GetSlotDeviceResource(Index);
	if (!DeviceResource)
	{
		ShaderResources[Index] = nullptr;
	}
	else if (ViewDescs[Index].IsBuffer())
	{
		ShaderResources[Index] = static_cast<FD3D12Buffer*>(static_cast<FRHIBuffer*>(DeviceResource));
	}
	else
	{
		ShaderResources[Index] = static_cast<FD3D12Texture*>(static_cast<FRHITexture*>(DeviceResource));
	}
}

void FD3D12DescriptorRange::WriteSlotDescriptor(int32 Index, const FD3D12ContextArray* Contexts)
{
	FD3D12Device* Device = GetParentDevice();
	const FD3D12DefaultViews& DefaultViews = Device->GetDefaultViews();

	ERHIDescriptorType DescriptorType;
	FD3D12OfflineDescriptor SourceDescriptor;

	if (FRHIViewableResource* DeviceResource = GetSlotDeviceResource(Index))
	{
		const FRHIViewDesc& ViewDesc = ViewDescs[Index];
		DescriptorType = RHIDescriptorTypeFromViewDesc(ViewDesc);

		const bool bWritten = UE::D3D12ViewUtils::WriteViewDescriptor(Device, DeviceResource, ViewDesc, ScratchDescriptor);
		SourceDescriptor = bWritten
			? ScratchDescriptor
			: (ViewDesc.IsSRV() ? DefaultViews.NullSRV : DefaultViews.NullUAV);
	}
	else
	{
		// Empty slots are cleared so they never keep a descriptor for a resource the range no longer references.
		const bool bClearAsSRV = EnumHasAnyFlags(GetDesc().TypeMask, ERHIDescriptorTypeMask::SRV);
		DescriptorType = bClearAsSRV ? ERHIDescriptorType::TextureSRV : ERHIDescriptorType::TextureUAV;
		SourceDescriptor = bClearAsSRV ? DefaultViews.NullSRV : DefaultViews.NullUAV;
	}

	const FRHIDescriptorHandle Handle(DescriptorType, Allocation.StartIndex + Index);
	FD3D12BindlessDescriptorManager& Manager = Device->GetBindlessDescriptorManager();

	if (Contexts)
	{
		Manager.UpdateDescriptor(*Contexts, Handle, SourceDescriptor);
	}
	else
	{
		Manager.InitializeDescriptor(Handle, SourceDescriptor);
	}
}

void FD3D12DescriptorRange::InitializeDescriptors()
{
	for (int32 Index = 0; Index < Resources.Num(); Index++)
	{
		UpdateSlotShaderResource(Index);

		if (ShaderResources[Index])
		{
			ShaderResources[Index]->AddRenameListener(&SlotListeners[Index]);
		}

		WriteSlotDescriptor(Index, nullptr);
	}
}

void FD3D12DescriptorRange::UpdateResources(const FD3D12ContextArray& Contexts, uint32 FirstResourceIndex, TConstArrayView<FRHIDescriptorResource> NewResources)
{
	const int32 NumResources = FMath::Min<int32>(NewResources.Num(), Resources.Num() - int32(FirstResourceIndex));

	for (int32 Offset = 0; Offset < NumResources; Offset++)
	{
		const int32 Index = int32(FirstResourceIndex) + Offset;
		const FRHIDescriptorResource& NewResource = NewResources[Offset];

		if (GetResource(Index) == NewResource)
		{
			continue;
		}

		if (ShaderResources[Index])
		{
			ShaderResources[Index]->RemoveRenameListener(&SlotListeners[Index]);
		}

		UpdateResource(Index, NewResource);
		UpdateSlotShaderResource(Index);

		if (ShaderResources[Index])
		{
			ShaderResources[Index]->AddRenameListener(&SlotListeners[Index]);
		}

		WriteSlotDescriptor(Index, &Contexts);
	}
}

FDescriptorRangeRHIRef FD3D12DynamicRHI::RHICreateDescriptorRange(FRHICommandListBase& RHICmdList, const FRHIDescriptorRangeDesc& Desc, TConstArrayView<FRHIDescriptorResource> InitialResources)
{
	FD3D12DescriptorRange* DescriptorRange = GetAdapter().CreateLinkedObject<FD3D12DescriptorRange>(FRHIGPUMask::All(),
		[&Desc, &InitialResources](FD3D12Device* Device, FRHIDescriptorRange* FirstLinkedObject)
		{
			if (FirstLinkedObject)
			{
				const FRHIDescriptorAllocation& SharedAllocation = static_cast<FD3D12DescriptorRange*>(FirstLinkedObject)->Allocation;
				if (SharedAllocation.Count > 0)
				{
					return new FD3D12DescriptorRange(Device, Desc, InitialResources, SharedAllocation, false);
				}
			}
			else if (TOptional<FRHIDescriptorAllocation> Allocation = Device->GetBindlessDescriptorAllocator().AllocateDescriptors(Desc.TypeMask, Desc.Count))
			{
				return new FD3D12DescriptorRange(Device, Desc, InitialResources, *Allocation, true);
			}

			return new FD3D12DescriptorRange(Device);
		});

	// Resources are renamed on the RHI timeline, so descriptor writes and listener registration must happen there too.
	RHICmdList.EnqueueLambdaMultiPipe(GetEnabledRHIPipelines(), FRHICommandListBase::EThreadFence::Enabled, TEXT("RHICreateDescriptorRange"),
		[DescriptorRange = TRefCountPtr<FD3D12DescriptorRange>(DescriptorRange)](const FRHIContextArray& Contexts)
		{
			for (FD3D12DescriptorRange::FLinkedObjectIterator RangeIt(DescriptorRange.GetReference()); RangeIt; ++RangeIt)
			{
				RangeIt->InitializeDescriptors();
			}
		});

	return DescriptorRange;
}

void FD3D12DynamicRHI::RHIUpdateDescriptorRange(FRHICommandListBase& RHICmdList, FRHIDescriptorRange* InDescriptorRange, uint32 FirstResourceIndex, TConstArrayView<FRHIDescriptorResource> InNewResources)
{
	FD3D12DescriptorRange* DescriptorRange = ResourceCast(InDescriptorRange);

	if (FirstResourceIndex < DescriptorRange->GetDesc().Count)
	{
		// Clamp the incoming resources to not exceed the range's capacity.
		TConstArrayView<FRHIDescriptorResource> NewResources = InNewResources.Left(DescriptorRange->GetDesc().Count - FirstResourceIndex);
		TConstArrayView<FRHIDescriptorResource> NewResourcesCmd = RHICmdList.IsTopOfPipe() ? RHICmdList.AllocArray(NewResources) : NewResources;

		RHICmdList.EnqueueLambdaMultiPipe(GetEnabledRHIPipelines(), FRHICommandListBase::EThreadFence::Enabled, TEXT("RHIUpdateDescriptorRange"),
			[DescriptorRange = TRefCountPtr<FD3D12DescriptorRange>(DescriptorRange), FirstResourceIndex, NewResources = MoveTemp(NewResourcesCmd)](const FRHIContextArray& Contexts)
			{
				const FD3D12ContextArray D3D12Contexts(Contexts);
				for (FD3D12DescriptorRange::FLinkedObjectIterator RangeIt(DescriptorRange.GetReference()); RangeIt; ++RangeIt)
				{
					RangeIt->UpdateResources(D3D12Contexts, FirstResourceIndex, NewResources);
				}
			});
	}
}

#endif // PLATFORM_SUPPORTS_BINDLESS_RENDERING
