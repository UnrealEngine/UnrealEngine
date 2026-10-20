// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RHIResources.h"

//
// RHI Descriptor Range - Experimental feature, these types may completely change in the future.
//
// Abstraction around allocating a contiguous range of descriptors and loading them in shaders.
// When bound to a shader, the offset into the platform bindless descriptor heap will be available in the shader.
//
// Each slot is described by a resource and the FRHIViewDesc of the view the slot should expose.
// The range creates and owns its descriptors; no RHI view objects are created or kept.
// When the RHI relocates a resource (e.g. a dynamic buffer renamed on lock), the range rewrites the affected slots.
// 
// Type Mask
//   Due to limitations on certain platforms, not all resource/view types can be in the same descriptor range. The types that can be used together are exposed
//   via 'GRHIGlobals.DescriptorTypeGroups'. Each element in the DescriptorTypeGroups array corresponds to a set of descriptor types (via mask) that can be
//   used together. Given how nuanced some of the descriptor types are, this may create friction in some uses of descriptor ranges.
// 
//   To make type mask support easier, consider using different descriptor ranges for read-only vs read-write resources.
// 
// Resource Lifetimes
//   The Descriptor Range will keep the resources assigned to it alive until the descriptor range is destroyed.
//
// Restrictions
//   Texture references, acceleration structures and UAV counters (append / atomic counter buffers) are not supported.
// 
// Support checks for this feature:
//   Shader support: FDataDrivenShaderPlatformInfo::GetSupportsDescriptorRange
//   Shader define:  PLATFORM_SUPPORTS_DESCRIPTOR_RANGE
//   Runtime:        GRHIGlobals.bSupportsDescriptorRange
// (These must be checked in addition to the normal bindless checks)
// 
// Creation:
//   FRHIDescriptorRangeDesc Desc{ Count, TypeMask };
//   TArray<FRHIDescriptorResource> Resources;
//   Resources.Emplace(FRHIDescriptorResource::DefaultSRV(Texture));
//   Resources.Emplace(Buffer, FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(Buffer));
//   FDescriptorRangeRHIRef DescriptorRange = RHICmdList.CreateDescriptorRange(Desc, Resources);
//   // Creation can fail if the platform descriptor heap is exhausted. Always check IsValid() before use.
//   if (DescriptorRange && DescriptorRange->IsValid()) { ... }
// 
// Updating:
//   TArray<FRHIDescriptorResource> Resources = ...;
//   RHICmdList.UpdateDescriptorRange(DescriptorRange, Offset, Resources);
//   // A default constructed FRHIDescriptorResource clears the slot to a null descriptor.
// 
// Shader binding:
//   SHADER_PARAMETER_DESCRIPTOR_RANGE(FDescriptorRange, DescriptorRange)
// 
// Shader access:
//   Texture2D MyTexture = GetDescriptorRangeSRV(Texture2D, DescriptorRange, Offset);
// 

// Stores info about the descriptor range. Also used to create one.
struct FRHIDescriptorRangeDesc
{
	// Number of descriptors in the range.
	uint32 Count = 0;

	// Mask of different descriptor types in the range. Types cannot cross groups exposed in GRHIGlobals.DescriptorTypeGroups
	ERHIDescriptorTypeMask TypeMask = ERHIDescriptorTypeMask::None;
};

// The data that is bound in the shaders.
struct FRHIDescriptorRangeShaderData
{
	// Offset into the platform's bindless descriptor heap where this range begins.
	uint32 StartIndex;

	// Number of descriptors in the range. Mirrors FRHIDescriptorRangeDesc::Count.
	uint32 Count;
};
static_assert(sizeof(FRHIDescriptorRangeShaderData) == sizeof(void*), "FRHIDescriptorRangeShaderData must be exactly the same size as a pointer");

// Describes the contents of a single descriptor range slot: a resource and the view of that resource the slot exposes.
// A null resource describes an empty slot, which is cleared to a null descriptor.
struct FRHIDescriptorResource
{
	FRHIDescriptorResource() = default;

	FRHIDescriptorResource(FRHIViewableResource* InResource, const FRHIViewDesc& InViewDesc)
		: Resource(InResource)
		, ViewDesc(InViewDesc)
	{
	}

	// Accept the builders returned by FRHIViewDesc::CreateBufferSRV() etc. directly, paired with the matching resource type like the view creation API.
	FRHIDescriptorResource(FRHIBuffer* InBuffer, const FRHIViewDesc::FBufferSRV::FInitializer& InViewDesc)
		: Resource(InBuffer)
		, ViewDesc(InViewDesc)
	{
	}

	FRHIDescriptorResource(FRHIBuffer* InBuffer, const FRHIViewDesc::FBufferUAV::FInitializer& InViewDesc)
		: Resource(InBuffer)
		, ViewDesc(InViewDesc)
	{
	}

	FRHIDescriptorResource(FRHITexture* InTexture, const FRHIViewDesc::FTextureSRV::FInitializer& InViewDesc)
		: Resource(InTexture)
		, ViewDesc(InViewDesc)
	{
	}

	FRHIDescriptorResource(FRHITexture* InTexture, const FRHIViewDesc::FTextureUAV::FInitializer& InViewDesc)
		: Resource(InTexture)
		, ViewDesc(InViewDesc)
	{
	}

	// Whole resource SRV of a texture, using the texture's own format and dimension.
	static FRHIDescriptorResource DefaultSRV(FRHITexture* InTexture)
	{
		return FRHIDescriptorResource(InTexture, FRHIViewDesc::CreateTextureSRV().SetDimensionFromTexture(InTexture));
	}

	bool operator==(const FRHIDescriptorResource& Other) const
	{
		return Resource == Other.Resource
			&& (Resource == nullptr || ViewDesc == Other.ViewDesc);
	}

	FRHIViewableResource* Resource = nullptr;
	FRHIViewDesc          ViewDesc;
};

class FRHIDescriptorRange : public FRHIResource
{
public:
	const FRHIDescriptorRangeDesc& GetDesc() const
	{
		return Desc;
	}

	bool IsValid() const
	{
		return GetDesc().TypeMask != ERHIDescriptorTypeMask::None;
	}

	virtual FRHIDescriptorRangeShaderData GetShaderData() const = 0;

	// Returns the resource and view description assigned to the given slot.
	FRHIDescriptorResource GetResource(int32 Index) const
	{
		checkSlow(Index >= 0 && Index < Resources.Num());
		return FRHIDescriptorResource(Resources[Index].GetReference(), ViewDescs[Index]);
	}

	int32 GetNumResources() const
	{
		return Resources.Num();
	}

protected:
	RHI_API FRHIDescriptorRange(const FRHIDescriptorRangeDesc& InDesc, TConstArrayView<FRHIDescriptorResource> InResources);
	RHI_API ~FRHIDescriptorRange();

	// Non-copyable due to manual AddRef/Release on resources.
	FRHIDescriptorRange(const FRHIDescriptorRange&) = delete;
	FRHIDescriptorRange& operator=(const FRHIDescriptorRange&) = delete;

	// Updates a single slot and manages AddRef/Release; subclasses should call this rather than writing to Resources/ViewDescs directly.
	RHI_API void UpdateResource(int32 Index, const FRHIDescriptorResource& InResource);

	// Batch variant of UpdateResource. Applies InResources starting at StartIndex.
	RHI_API void UpdateResources(int32 StartIndex, TConstArrayView<FRHIDescriptorResource> InResources);

	const FRHIDescriptorRangeDesc Desc;

	// Resources assigned to this range. Sized to Desc.Count.
	TArray<TRefCountPtr<FRHIViewableResource>> Resources;

	// Parallel array storing the view description for each slot. Sized to Desc.Count.
	TArray<FRHIViewDesc> ViewDescs;
};
