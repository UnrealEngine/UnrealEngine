// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VulkanHeapBindings.h"

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING

#include "Algo/Find.h"
#include "RHICoreShader.h"
#include "RHIDescriptorRange.h"
#include "RHIShaderParametersShared.h"
#include "RHIUniformBufferUtilities.h"
#include "VulkanContext.h"
#include "VulkanResources.h"

// Bindless shaders read their resources through bindless indices, so the resource table walk only has uniform blocks to bind
struct FVulkanHeapStageBindings::FResourceBinder
{
	FVulkanHeapStageBindings& Bindings;
	const bool bAllowUniformBlocks;

	void SetTexture(FRHITexture*, uint32) {}
	void SetSRV(FRHIShaderResourceView*, uint32) {}
	void SetUAV(FRHIUnorderedAccessView*, uint32) {}
	void SetSampler(FRHISamplerState*, uint32) {}
	void SetResourceCollection(FRHIResourceCollection*, uint32) {}
	void SetDescriptorRange(FRHIDescriptorRange*, uint32) {}

	void SetUniformBlock(FRHIShaderResourceView* SRV, uint8 BindIndex)
	{
		checkf(bAllowUniformBlocks, TEXT("Uniform blocks need transient descriptors from the context."));
		check(BindIndex < Bindings.Shader->GetCodeHeader().NumBoundUniformBuffers);
		Bindings.UniformBlocks[BindIndex] = SRV;
		Bindings.UniformBlockMask |= (uint16)(1u << BindIndex);
	}
};

uint16 FVulkanHeapStageBindings::GetBoundUniformBufferMask() const
{
	uint16 Mask = 0;
	for (uint32 Slot = 0; Slot < MaxSlots; ++Slot)
	{
		if (UniformBuffers[Slot])
		{
			Mask |= (uint16)(1u << Slot);
		}
	}
	return Mask;
}

void FVulkanHeapStageBindings::SetShader(const FVulkanShader* InShader)
{
	check(!InShader || InShader->UsesBindless());

	Shader = InShader;

	const uint64 NewShaderKey = InShader ? InShader->GetShaderKey() : 0;
	if (ShaderKey == NewShaderKey)
	{
		return;
	}
	ShaderKey = NewShaderKey;

	// Slots mean something else for the new shader
	UniformBlockMask = 0;
	DirtyUniformBuffers = GetBoundUniformBufferMask();

	// Kept allocated, stages keep switching between shaders of different sizes
	PackedGlobals.SetNumUninitialized(InShader ? InShader->GetCodeHeader().PackedGlobalsSize : 0, EAllowShrinking::No);
}

void FVulkanHeapStageBindings::Invalidate()
{
	UniformBlockMask = 0;
	DirtyUniformBuffers = MAX_uint16;
}

void FVulkanHeapStageBindings::BindUniformBuffer(uint32 BufferIndex, FRHIUniformBuffer* UniformBuffer)
{
	check(Shader && (BufferIndex < MaxSlots));

	const FVulkanShaderHeader& CodeHeader = Shader->GetCodeHeader();
	checkfSlow(!CodeHeader.UniformBufferInfos[BufferIndex].LayoutHash || (CodeHeader.UniformBufferInfos[BufferIndex].LayoutHash == UniformBuffer->GetLayout().GetHash()),
		TEXT("Mismatched UB layout! Got hash 0x%x, expected 0x%x!"), UniformBuffer->GetLayout().GetHash(), CodeHeader.UniformBufferInfos[BufferIndex].LayoutHash);

	const uint16 SlotBit = (uint16)(1u << BufferIndex);

	// Slots past the constant buffers only hold resources
	bool bHasResources = true;
	if (BufferIndex < CodeHeader.NumBoundUniformBuffers)
	{
		BindlessIndices[BufferIndex] = ResourceCast(UniformBuffer)->GetBindlessHandle().GetIndex();
		UniformBlockMask &= ~SlotBit;
		bHasResources = (CodeHeader.UniformBufferInfos[BufferIndex].bHasResources != 0);
	}

	if (bHasResources)
	{
		UniformBuffers[BufferIndex] = UniformBuffer;
		DirtyUniformBuffers |= SlotBit;
	}
}

void FVulkanHeapStageBindings::SetPackedGlobal(uint32 ByteOffset, uint32 NumBytes, const void* Value)
{
	check((ByteOffset + NumBytes <= (uint32)PackedGlobals.Num()) && ((ByteOffset & 3) == 0) && ((NumBytes & 3) == 0));
	FMemory::Memcpy(PackedGlobals.GetData() + ByteOffset, Value, NumBytes);
}

void FVulkanHeapStageBindings::SetShaderParameters(TConstArrayView<uint8> ParametersData, TConstArrayView<FRHIShaderParameter> Parameters,
	TConstArrayView<FRHIShaderParameterResource> ResourceParameters, TConstArrayView<FRHIShaderParameterResource> BindlessParameters)
{
	check(Shader);

	for (const FRHIShaderParameter& Parameter : Parameters)
	{
		checkSlow(Parameter.BufferIndex == 0);
		SetPackedGlobal(Parameter.BaseIndex, Parameter.ByteSize, &ParametersData[Parameter.ByteOffset]);
	}

	for (const FRHIShaderParameterResource& Parameter : BindlessParameters)
	{
		if (!Parameter.Resource)
		{
			continue;
		}

		if (Parameter.Type == FRHIShaderParameterResource::EType::UniformBuffer)
		{
			// The shader reads the handles stored in the uniform buffer, only the texture render times are left to update
			UE::RHI::Private::SetAllUniformBufferResourcesForBindless(FResourceBinder{ *this, false }, static_cast<FRHIUniformBuffer*>(Parameter.Resource));
		}
		else if (Parameter.Type == FRHIShaderParameterResource::EType::DescriptorRange)
		{
			const FRHIDescriptorRangeShaderData ShaderData = static_cast<FRHIDescriptorRange*>(Parameter.Resource)->GetShaderData();
			SetPackedGlobal(Parameter.Index, sizeof(ShaderData), &ShaderData);
		}
		else
		{
			const FRHIDescriptorHandle Handle = UE::RHICore::GetBindlessParameterHandle(Parameter);
			checkf(Handle.IsValid(), TEXT("Vulkan resource did not provide a valid descriptor handle. Please validate that all Vulkan types can provide this or that the resource is still valid."));
			const uint32 BindlessIndex = Handle.GetIndex();
			SetPackedGlobal(Parameter.Index, sizeof(BindlessIndex), &BindlessIndex);
		}
	}

	for (const FRHIShaderParameterResource& Parameter : ResourceParameters)
	{
		switch (Parameter.Type)
		{
		case FRHIShaderParameterResource::EType::UniformBuffer:
			BindUniformBuffer(Parameter.Index, static_cast<FRHIUniformBuffer*>(Parameter.Resource));
			break;
		case FRHIShaderParameterResource::EType::Texture:
		case FRHIShaderParameterResource::EType::ResourceView:
		case FRHIShaderParameterResource::EType::UnorderedAccessView:
		case FRHIShaderParameterResource::EType::Sampler:
		case FRHIShaderParameterResource::EType::ResourceCollection:
			break;
		default:
			checkf(false, TEXT("Unhandled resource type?"));
			break;
		}
	}
}

void FVulkanHeapStageBindings::ApplyStaticUniformBuffers(const FRHIShader& ShaderRHI, const TArray<FRHIUniformBuffer*>& StaticUniformBuffers)
{
	UE::RHICore::ApplyStaticUniformBuffers(&ShaderRHI, StaticUniformBuffers,
		[this](int32 BufferIndex, FRHIUniformBuffer* UniformBuffer)
		{
			BindUniformBuffer(BufferIndex, UniformBuffer);
		});
}

void FVulkanHeapStageBindings::SetResourcesFromTables(const FRHIShader& ShaderRHI, bool bAllowUniformBlocks
#if ENABLE_RHI_VALIDATION
	, RHIValidation::FTracker* Tracker
#endif
)
{
	UE::RHI::Private::SetUniformBufferResourcesFromTables(
		FResourceBinder{ *this, bAllowUniformBlocks }
		, ShaderRHI
		, DirtyUniformBuffers
		, UniformBuffers
#if ENABLE_RHI_VALIDATION
		, Tracker
#endif
	);
}

void FVulkanHeapStageBindings::ResolveUniformBlocks(TConstArrayView<FVulkanCommandListContext::FPendingUniformBlockOffset> PendingOffsets, FVulkanCommandListContext& DescriptorAllocator)
{
	const uint64 OffsetAlignment = DescriptorAllocator.Device.GetLimits().minUniformBufferOffsetAlignment;

	for (uint32 RemainingMask = UniformBlockMask; RemainingMask != 0; RemainingMask &= (RemainingMask - 1))
	{
		const uint32 Slot = FMath::CountTrailingZeros(RemainingMask);
		FRHIShaderResourceView* SRV = UniformBlocks[Slot];

		const FVulkanCommandListContext::FPendingUniformBlockOffset* PendingOffset = Algo::FindBy(PendingOffsets, SRV, &FVulkanCommandListContext::FPendingUniformBlockOffset::SRV);
		const uint32 DynamicOffset = PendingOffset ? PendingOffset->Offset : 0u;

		FVulkanBuffer* VulkanBuffer = ResourceCast(SRV->GetBuffer());
		const uint32 SRVOffset = SRV->GetDesc().Buffer.SRV.OffsetInBytes;
		UE::RHI::Private::ValidateUniformBlockBind(*SRV, VulkanBuffer->GetOffset() + SRVOffset, DynamicOffset, OffsetAlignment);

		// Bindless layouts have no dynamic offset slots, so the offset is folded into the descriptor
		const VkDeviceAddress Address = VulkanBuffer->GetDeviceAddress() + SRVOffset + DynamicOffset;
		const uint32 BindSize = UE::RHI::Private::GetUniformBlockBindSize(*SRV);
		BindlessIndices[Slot] = DescriptorAllocator.AllocateTransientUniformBlockDescriptor(Address, BindSize).GetIndex();
	}
}

bool FVulkanHeapStageBindings::GetBindingPushData(uint64 GlobalsAddress, FVulkanBindingPushData& OutPushData) const
{
	if (!Shader)
	{
		return false;
	}

	const FVulkanShaderHeader& CodeHeader = Shader->GetCodeHeader();
	if (CodeHeader.NumBoundUniformBuffers == 0)
	{
		return false;
	}
	checkf(CodeHeader.NumBoundUniformBuffers <= MaxSlots, TEXT("Shader has more uniform buffers than is permitted in bindless."));

	// The first uniform buffer slot holds the packed globals when the shader has some
	OutPushData.GlobalsAddressOrFirstBinding = (CodeHeader.PackedGlobalsSize > 0) ? GlobalsAddress : (uint64)BindlessIndices[0];
	OutPushData.Bindings = {};
	if (CodeHeader.NumBoundUniformBuffers > 1)
	{
		OutPushData.Bindings = MakeConstArrayView(&BindlessIndices[1], CodeHeader.NumBoundUniformBuffers - 1);
	}

	return true;
}

#endif // PLATFORM_SUPPORTS_BINDLESS_RENDERING
