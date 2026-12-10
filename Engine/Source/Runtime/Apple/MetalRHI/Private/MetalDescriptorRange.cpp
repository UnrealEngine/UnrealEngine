// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalDescriptorRange.cpp: Metal RHI descriptor range implementation.
=============================================================================*/

#include "MetalDescriptorRange.h"

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING

#include "MetalBindlessDescriptors.h"
#include "MetalDevice.h"
#include "MetalDynamicRHI.h"
#include "MetalRHIContext.h"
#include "MetalStateCache.h"
#include "MetalViewUtils.h"

FMetalDescriptorRange::FSlot::FSlot(FMetalDevice& InDevice, FRHIViewableResource* InResource, const FRHIViewDesc& InViewDesc, FRHIDescriptorHandle InHandle)
	: FMetalResourceViewBase(InDevice)
	, Resource(InResource)
	, ViewDesc(InViewDesc)
	, Handle(InHandle)
{
}

FMetalViewableResource* FMetalDescriptorRange::FSlot::GetBaseResource() const
{
	return ViewDesc.IsBuffer()
		? static_cast<FMetalViewableResource*>(ResourceCast(static_cast<FRHIBuffer*>(Resource.GetReference())))
		: static_cast<FMetalViewableResource*>(ResourceCast(static_cast<FRHITexture*>(Resource.GetReference())));
}

void FMetalDescriptorRange::FSlot::Initialize(FMetalRHICommandContext& Context)
{
	LinkToResource(GetBaseResource());
	UpdateView(&Context, true);
}

void FMetalDescriptorRange::FSlot::UpdateView(FMetalRHICommandContext* Context, const bool bConstructing)
{
	MTL_SCOPED_AUTORELEASE_POOL;

	Invalidate();

	SetViewData(ViewDesc.IsSRV()
		? UE::MetalViewUtils::TranslateSRV(Device, Resource.GetReference(), ViewDesc, nullptr)
		: UE::MetalViewUtils::TranslateUAV(Device, Resource.GetReference(), ViewDesc));

	// The slot's descriptor may already be in use by the GPU, so it is never written immediately.
	if (HasView())
	{
		Device.GetBindlessDescriptorManager()->UpdateDescriptor(Context, Handle, this, EMetalDescriptorUpdateType::GPU);
	}
	else
	{
		Context->EnqueueDescriptorUpdate(Handle, IRDescriptorTableEntry{});
	}
}

FMetalDescriptorRange::FMetalDescriptorRange()
	: FRHIDescriptorRange(FRHIDescriptorRangeDesc(), {})
	, Allocation(0, 0)
{
}

FMetalDescriptorRange::FMetalDescriptorRange(FMetalDevice& InDevice, const FRHIDescriptorRangeDesc& InDesc, TConstArrayView<FRHIDescriptorResource> InResources, FRHIDescriptorAllocation InAllocation)
	: FRHIDescriptorRange(InDesc, InResources)
	, Device(&InDevice)
	, Allocation(InAllocation)
{
	Slots.Reserve(InDesc.Count);
	for (int32 Index = 0; Index < int32(InDesc.Count); Index++)
	{
		Slots.Emplace(CreateSlot(Index, GetResource(Index)));
	}
}

FMetalDescriptorRange::~FMetalDescriptorRange()
{
	if (Allocation.Count > 0)
	{
		Device->GetBindlessDescriptorManager()->FreeDescriptors(Allocation);
	}
}

FRHIDescriptorRangeShaderData FMetalDescriptorRange::GetShaderData() const
{
	FRHIDescriptorRangeShaderData ShaderData{};
	ShaderData.StartIndex = Allocation.StartIndex;
	ShaderData.Count = Allocation.Count;
	return ShaderData;
}

TUniquePtr<FMetalDescriptorRange::FSlot> FMetalDescriptorRange::CreateSlot(int32 Index, const FRHIDescriptorResource& InResource) const
{
	if (!InResource.Resource)
	{
		return nullptr;
	}

	const FRHIDescriptorHandle Handle(RHIDescriptorTypeFromViewDesc(InResource.ViewDesc), Allocation.StartIndex + Index);
	return MakeUnique<FSlot>(*Device, InResource.Resource, InResource.ViewDesc, Handle);
}

void FMetalDescriptorRange::InitializeSlot(FMetalRHICommandContext& Context, int32 Index)
{
	if (Slots[Index])
	{
		Slots[Index]->Initialize(Context);
	}
	else
	{
		// Empty slots are cleared so they never keep a descriptor for a resource the range no longer references.
		const FRHIDescriptorHandle Handle(ERHIDescriptorType::TextureSRV, Allocation.StartIndex + Index);
		Context.EnqueueDescriptorUpdate(Handle, IRDescriptorTableEntry{});
	}
}

void FMetalDescriptorRange::InitializeDescriptors(FMetalRHICommandContext& Context)
{
	for (int32 Index = 0; Index < Slots.Num(); Index++)
	{
		InitializeSlot(Context, Index);
	}
}

void FMetalDescriptorRange::UpdateResources(FMetalRHICommandContext& Context, uint32 FirstResourceIndex, TConstArrayView<FRHIDescriptorResource> NewResources)
{
	for (int32 Offset = 0; Offset < NewResources.Num(); Offset++)
	{
		const int32 Index = int32(FirstResourceIndex) + Offset;
		const FRHIDescriptorResource& NewResource = NewResources[Offset];

		if (GetResource(Index) == NewResource)
		{
			continue;
		}

		UpdateResource(Index, NewResource);

		// Destroying the old slot unlinks it, so a rename of the old resource can no longer overwrite this slot.
		Slots[Index] = CreateSlot(Index, NewResource);
		InitializeSlot(Context, Index);
	}
}

void FMetalDescriptorRange::MakeResident(FMetalStateCache& StateCache, EMetalShaderStages Stage) const
{
	for (const TUniquePtr<FSlot>& Slot : Slots)
	{
		if (Slot && Slot->HasView())
		{
			if (Slot->GetViewDesc().IsSRV())
			{
				StateCache.IRMakeSRVResident(Stage, *Slot);
			}
			else
			{
				StateCache.IRMakeUAVResident(Stage, *Slot);
			}
		}
	}
}

FDescriptorRangeRHIRef FMetalDynamicRHI::RHICreateDescriptorRange(FRHICommandListBase& RHICmdList, const FRHIDescriptorRangeDesc& Desc, TConstArrayView<FRHIDescriptorResource> InitialResources)
{
	MTL_SCOPED_AUTORELEASE_POOL;

	FMetalBindlessDescriptorManager* BindlessDescriptorManager = Device->GetBindlessDescriptorManager();
	check(BindlessDescriptorManager);

	TOptional<FRHIDescriptorAllocation> Allocation = BindlessDescriptorManager->AllocateDescriptors(Desc.TypeMask, Desc.Count);
	if (!Allocation)
	{
		return new FMetalDescriptorRange();
	}

	FMetalDescriptorRange* DescriptorRange = new FMetalDescriptorRange(*Device, Desc, InitialResources, *Allocation);

	// Resources are renamed on the RHI timeline, so the descriptor writes and the registration for renames must happen there too.
	RHICmdList.EnqueueLambda(FRHICommandListBase::EThreadFence::Enabled, TEXT("RHICreateDescriptorRange"),
		[DescriptorRange = TRefCountPtr<FMetalDescriptorRange>(DescriptorRange)](FRHICommandListBase& ExecutingCmdList)
		{
			DescriptorRange->InitializeDescriptors(FMetalRHICommandContext::Get(ExecutingCmdList));
		});

	return DescriptorRange;
}

void FMetalDynamicRHI::RHIUpdateDescriptorRange(FRHICommandListBase& RHICmdList, FRHIDescriptorRange* InDescriptorRange, uint32 FirstResourceIndex, TConstArrayView<FRHIDescriptorResource> InNewResources)
{
	FMetalDescriptorRange* DescriptorRange = static_cast<FMetalDescriptorRange*>(InDescriptorRange);

	if (FirstResourceIndex < DescriptorRange->GetDesc().Count)
	{
		TConstArrayView<FRHIDescriptorResource> NewResources = InNewResources.Left(DescriptorRange->GetDesc().Count - FirstResourceIndex);
		TConstArrayView<FRHIDescriptorResource> NewResourcesCmd = RHICmdList.IsTopOfPipe() ? RHICmdList.AllocArray(NewResources) : NewResources;

		RHICmdList.EnqueueLambda(FRHICommandListBase::EThreadFence::Enabled, TEXT("RHIUpdateDescriptorRange"),
			[DescriptorRange = TRefCountPtr<FMetalDescriptorRange>(DescriptorRange), FirstResourceIndex, NewResources = NewResourcesCmd](FRHICommandListBase& ExecutingCmdList)
			{
				DescriptorRange->UpdateResources(FMetalRHICommandContext::Get(ExecutingCmdList), FirstResourceIndex, NewResources);
			});
	}
}

#endif // PLATFORM_SUPPORTS_BINDLESS_RENDERING
