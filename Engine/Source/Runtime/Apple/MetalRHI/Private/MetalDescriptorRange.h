// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalDescriptorRange.h: Metal RHI descriptor range definitions.
=============================================================================*/

#pragma once

#include "MetalRHIPrivate.h"

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
#include "RHIDescriptorRange.h"
#include "RHIDescriptorAllocator.h"
#include "MetalResources.h"

class FMetalDevice;
class FMetalStateCache;
class FMetalRHICommandContext;

// Owns a contiguous block of descriptors in the standard bindless heap and writes them without creating RHI views.
// Each slot keeps the Metal objects its descriptor points at, and is rewritten when the resource is renamed or moved.
class FMetalDescriptorRange final : public FRHIDescriptorRange
{
public:
	// Invalid range, returned when allocation fails.
	FMetalDescriptorRange();
	FMetalDescriptorRange(FMetalDevice& InDevice, const FRHIDescriptorRangeDesc& InDesc, TConstArrayView<FRHIDescriptorResource> InResources, FRHIDescriptorAllocation InAllocation);
	virtual ~FMetalDescriptorRange();

	virtual FRHIDescriptorRangeShaderData GetShaderData() const override;

	// Must run on the RHI timeline.
	void InitializeDescriptors(FMetalRHICommandContext& Context);

	// Must run on the RHI timeline. NewResources must already be clamped to the range's capacity.
	void UpdateResources(FMetalRHICommandContext& Context, uint32 FirstResourceIndex, TConstArrayView<FRHIDescriptorResource> NewResources);

	void MakeResident(FMetalStateCache& StateCache, EMetalShaderStages Stage) const;

private:
	// The Metal objects behind one slot's descriptor. Linked into the resource so renames rewrite the descriptor.
	class FSlot final : public FMetalResourceViewBase
	{
	public:
		FSlot(FMetalDevice& InDevice, FRHIViewableResource* InResource, const FRHIViewDesc& InViewDesc, FRHIDescriptorHandle InHandle);

		virtual void UpdateView(FMetalRHICommandContext* Context, const bool bConstructing) override;

		void Initialize(FMetalRHICommandContext& Context);

		const FRHIViewDesc& GetViewDesc() const
		{
			return ViewDesc;
		}

		// Null views (e.g. zero sized buffers) have no Metal objects.
		bool HasView() const
		{
			return GetMetalType() != EMetalType::Null;
		}

	private:
		FMetalViewableResource* GetBaseResource() const;

		TRefCountPtr<FRHIViewableResource> Resource;
		FRHIViewDesc ViewDesc;
		FRHIDescriptorHandle Handle;
	};

	// Returns nullptr for an empty slot.
	TUniquePtr<FSlot> CreateSlot(int32 Index, const FRHIDescriptorResource& InResource) const;
	void InitializeSlot(FMetalRHICommandContext& Context, int32 Index);

	FMetalDevice* Device = nullptr;
	FRHIDescriptorAllocation Allocation;

	// Sized to Desc.Count, nullptr for empty slots. Only touched on the RHI timeline after creation.
	TArray<TUniquePtr<FSlot>> Slots;
};

#endif // PLATFORM_SUPPORTS_BINDLESS_RENDERING
