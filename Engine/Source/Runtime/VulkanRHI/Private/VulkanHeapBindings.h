// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING

#include "VulkanRHIPrivate.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StaticArray.h"
#include "RHIShaderParameters.h"
#include "VulkanContext.h"
#include "VulkanPipelineState.h"

class FRHIShader;
class FRHIShaderResourceView;
class FRHIUniformBuffer;
class FVulkanShader;

// Uniform buffer bindings of one shader stage of a pipeline that uses descriptor heaps (see FVulkanCommonPipelineState::UsesHeapBindings).
// Reads nothing from the context: the other state it needs is passed in, so bindings can also be resolved outside of a context's pending state.
class FVulkanHeapStageBindings
{
public:
	static constexpr uint32 MaxSlots = VulkanBindless::MaxUniformBuffersPerStage;
	static_assert(MaxSlots == FVulkanCommandListContext::MAX_UNIFORM_BUFFERS_PER_SHADER_STAGE, "Uniform buffer slot masks are 16 bits.");

	// Follows the stage's shader. Bound slots are re-walked and uniform blocks dropped when the shader changes.
	void SetShader(const FVulkanShader* InShader);

	const FVulkanShader* GetShader() const
	{
		return Shader;
	}

	// Forces the next resource table walk and drops the uniform blocks, whose views may not outlive the recording.
	void Invalidate();

	void BindUniformBuffer(uint32 BufferIndex, FRHIUniformBuffer* UniformBuffer);

	void ApplyStaticUniformBuffers(const FRHIShader& ShaderRHI, const TArray<FRHIUniformBuffer*>& StaticUniformBuffers);

	// Walks the resources of the dirty uniform buffers for validation and texture render times, and records their uniform blocks.
	// Callers that can't give uniform blocks transient descriptors pass bAllowUniformBlocks = false.
	void SetResourcesFromTables(const FRHIShader& ShaderRHI, bool bAllowUniformBlocks
#if ENABLE_RHI_VALIDATION
		, RHIValidation::FTracker* Tracker
#endif
	);

	// Gives each uniform block a transient descriptor at the offset set by RHISetUniformBlockOffset (0 when none was set).
	void ResolveUniformBlocks(TConstArrayView<FVulkanCommandListContext::FPendingUniformBlockOffset> PendingOffsets, FVulkanCommandListContext& DescriptorAllocator);

	// Writes the loose parameters and bindless handles into the packed globals and binds the uniform buffers.
	// Other resource parameters are ignored, bindless shaders read them through their handles.
	void SetShaderParameters(TConstArrayView<uint8> ParametersData, TConstArrayView<FRHIShaderParameter> Parameters,
		TConstArrayView<FRHIShaderParameterResource> ResourceParameters, TConstArrayView<FRHIShaderParameterResource> BindlessParameters);

	// Empty when the shader has no packed globals
	TConstArrayView<uint8> GetPackedGlobals() const
	{
		return PackedGlobals;
	}

	// Same layout as FVulkanCommandBuffer::SetBindingPushConstants. Returns false when the stage has no shader or no uniform buffers.
	// GlobalsAddress is only read when the shader has packed globals, OutPushData.Bindings views these bindings.
	bool GetBindingPushData(uint64 GlobalsAddress, FVulkanBindingPushData& OutPushData) const;

private:
	struct FResourceBinder;

	uint16 GetBoundUniformBufferMask() const;

	void SetPackedGlobal(uint32 ByteOffset, uint32 NumBytes, const void* Value);

	const FVulkanShader* Shader = nullptr;

	// Compared instead of the shader pointer, a new shader can reuse the address of a released one
	uint64 ShaderKey = 0;

	// Uniform buffers whose resources are walked by SetResourcesFromTables, with a dirty bit per slot
	TStaticArray<FRHIUniformBuffer*, MaxSlots> UniformBuffers{ InPlace, nullptr };
	uint16 DirtyUniformBuffers = 0;

	// Bindless index pushed for each uniform buffer slot of the shader
	TStaticArray<uint32, MaxSlots> BindlessIndices{ InPlace, 0u };

	// Views bound as uniform buffers by the resource tables, ResolveUniformBlocks gives them a transient descriptor
	TStaticArray<FRHIShaderResourceView*, MaxSlots> UniformBlocks{ InPlace, nullptr };
	uint16 UniformBlockMask = 0;

	// Shader parameters outside of uniform buffers, sized for the shader and uploaded for each draw or dispatch
	TArray<uint8> PackedGlobals;
};

#endif // PLATFORM_SUPPORTS_BINDLESS_RENDERING
