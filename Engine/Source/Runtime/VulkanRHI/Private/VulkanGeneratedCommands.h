// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VulkanMemory.h"
#include "RHIResources.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "HAL/CriticalSection.h"
#include "Templates/RefCounting.h"
#include "Templates/UniquePtr.h"

class FVulkanCommandBuffer;
class FVulkanContextCommon;
class FVulkanDevice;
class FVulkanShader;

// Execution sets, commands layouts and preprocess memory used to execute shader bundles with VK_EXT_device_generated_commands.
class FVulkanGeneratedCommandsManager
{
public:
	// Push data of one shader stage: 64-bit globals address (or first uniform buffer index) followed by the other uniform buffer bindless indices,
	// see FVulkanBindlessDescriptorManager::GetBindingPushDataOffset.
	static constexpr uint32 StageBlockSize = 72;

	// Compute sequence layout: execution set slot, compute stage block, VkDispatchIndirectCommand
	static constexpr uint32 ComputeStageBlockOffset = sizeof(uint32);
	static constexpr uint32 ComputeDispatchOffset = ComputeStageBlockOffset + StageBlockSize;
	static constexpr uint32 ComputeSequenceStride = ComputeDispatchOffset + 3 * sizeof(uint32);

	// Graphics sequence layout: execution set slots of both stages, VS/MS and PS stage blocks, VkDrawIndirectCountIndirectCommandEXT
	static constexpr uint32 GraphicsStageBlocksOffset = 2 * sizeof(uint32);
	static constexpr uint32 GraphicsDrawOffset = GraphicsStageBlocksOffset + 2 * StageBlockSize;
	static constexpr uint32 GraphicsSequenceStride = GraphicsDrawOffset + sizeof(VkDrawIndirectCountIndirectCommandEXT);

	// Shaders of an execution set share their stages and, with a fragment stage, their fragment output interface
	struct FExecutionSetKey
	{
		VkShaderStageFlags Stages = 0;
		uint32 FragmentInterface = 0;

		bool operator==(const FExecutionSetKey& Other) const
		{
			return (Stages == Other.Stages) && (FragmentInterface == Other.FragmentInterface);
		}

		friend uint32 GetTypeHash(const FExecutionSetKey& Key)
		{
			return HashCombineFast(::GetTypeHash(Key.Stages), ::GetTypeHash(Key.FragmentInterface));
		}
	};

	// Shader object of one stage of an execution set
	struct FStageShader
	{
		FVulkanShader* Shader = nullptr;
		uint32 SpecializationHash = 0;
	};

	explicit FVulkanGeneratedCommandsManager(FVulkanDevice& InDevice);
	~FVulkanGeneratedCommandsManager();

	// Whether a bundle mode can execute natively on this device
	bool SupportsMode(ERHIShaderBundleMode Mode) const;

	static VkShaderStageFlags GetModeStages(ERHIShaderBundleMode Mode);

	// Finds or adds the shader object of each stage (in ascending stage bit order) to the key's execution set and writes their slots,
	// returns false when the set is full. The first shaders added become the set's initial shaders and stay alive with the set.
	bool FindOrAddShaders(const FExecutionSetKey& Key, TConstArrayView<FStageShader> StageShaders, TArrayView<uint32> OutSlots);

	// Binds the initial shaders of the key's execution set and executes NumSequences sequences of the mode's layout from the stream at StreamAddress
	// in the context's command buffer. Returns false without recording anything when there isn't enough preprocess memory.
	bool ExecuteGeneratedCommands(FVulkanContextCommon& Context, const FExecutionSetKey& Key, ERHIShaderBundleMode Mode, VkDeviceAddress StreamAddress, uint32 NumSequences);

	// Recycles preprocess memory of completed command buffers.
	void UpdatePreprocessBlocks();

	// Removes a shader object from the execution sets, call once the GPU is done with it and before destroying it.
	void OnShaderObjectDestroyed(VkShaderEXT ShaderObject);

	// Lets go of the initial shaders at shutdown, before the last pending deletes are processed. No more generated commands can be executed.
	void ReleaseInitialShaders();

private:
	struct FPreprocessRequirementsKey
	{
		ERHIShaderBundleMode Mode;
		uint32 SequenceCount;

		bool operator==(const FPreprocessRequirementsKey& Other) const
		{
			return (Mode == Other.Mode) && (SequenceCount == Other.SequenceCount);
		}

		friend uint32 GetTypeHash(const FPreprocessRequirementsKey& Key)
		{
			return HashCombineFast(::GetTypeHash((uint8)Key.Mode), ::GetTypeHash(Key.SequenceCount));
		}
	};

	struct FExecutionSet
	{
		VkIndirectExecutionSetEXT Handle = VK_NULL_HANDLE;
		TArray<TRefCountPtr<FVulkanShader>, TInlineAllocator<2>> InitialShaders;
		TArray<uint32, TInlineAllocator<2>> InitialSpecializationHashes;
		TArray<VkShaderStageFlagBits, TInlineAllocator<2>> InitialShaderStages;
		uint32 MaxShaderCount = 0;
		uint32 NumAllocatedSlots = 0;
		TArray<uint32> FreeSlots;
		TMap<VkShaderEXT, uint32> Slots;

		// Live shader object rewritten into released slots, null once the initial shaders were released
		VkShaderEXT FillerShaderObject = VK_NULL_HANDLE;

		// Lives as long as the set, the validation layer keeps the creation info's pointer to it (shallow copy of VkIndirectExecutionSetInfoEXT)
		VkIndirectExecutionSetShaderInfoEXT ShaderInfo = {};
		TArray<VkShaderEXT, TInlineAllocator<2>> CreationInitialShaderObjects;

		// Requirements depend on the set's contents, emptied whenever the set is updated. Executes add to it under RequirementsLock.
		TMap<FPreprocessRequirementsKey, VkMemoryRequirements> PreprocessRequirements;
	};

	struct FPreprocessBlock
	{
		VkBuffer Buffer = VK_NULL_HANDLE;
		VulkanRHI::FDeviceMemoryAllocation* Memory = nullptr;
		VkDeviceAddress Address = 0;
		VkDeviceSize Size = 0;
		VkDeviceSize Offset = 0;
		TArray<FVulkanSyncPointRef> SyncPoints;
	};

	FExecutionSet* CreateExecutionSet(const FExecutionSetKey& Key, TConstArrayView<FStageShader> StageShaders, TConstArrayView<VkShaderEXT> ShaderObjects);
	void UpdateExecutionSet(FExecutionSet& ExecutionSet, TConstArrayView<VkWriteIndirectExecutionSetShaderEXT> Writes);
	void CreateCommandsLayout(ERHIShaderBundleMode Mode);

	// The caller holds ExecutionSetLock
	static void BindInitialShaders(const FExecutionSet& ExecutionSet, VkShaderStageFlags Stages, FVulkanCommandBuffer& CommandBuffer);
	VkMemoryRequirements GetPreprocessRequirements(FExecutionSet& ExecutionSet, ERHIShaderBundleMode Mode, uint32 MaxSequenceCount);

	// Device address of preprocess memory owned by the context's current command buffer, 0 if the requirements can't be met.
	VkDeviceAddress AllocPreprocessMemory(FVulkanContextCommon& Context, const VkMemoryRequirements& Requirements);
	FPreprocessBlock* CreatePreprocessBlock(const VkMemoryRequirements& Requirements);
	void DestroyPreprocessBlock(FPreprocessBlock* Block);

	FVulkanDevice& Device;

	// Updates of an execution set must be externally synchronized with its uses: they hold the write lock, executes and requirements queries
	// the read lock. Async compute contexts translate concurrently and shader objects are destroyed from the deferred deletion task.
	FRWLock ExecutionSetLock;
	TMap<FExecutionSetKey, TUniquePtr<FExecutionSet>> ExecutionSets;

	VkIndirectCommandsLayoutEXT CommandsLayouts[(int32)ERHIShaderBundleMode::MAX] = {};

	FCriticalSection RequirementsLock;

	FCriticalSection PreprocessLock;
	FPreprocessBlock* CurrentPreprocessBlock = nullptr;
	TArray<FPreprocessBlock*> BusyPreprocessBlocks;
	TArray<FPreprocessBlock*> AvailablePreprocessBlocks;
};
