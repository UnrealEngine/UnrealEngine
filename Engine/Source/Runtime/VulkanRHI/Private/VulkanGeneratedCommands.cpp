// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VulkanGeneratedCommands.h"
#include "VulkanRHIPrivate.h"
#include "VulkanBindlessDescriptorManager.h"
#include "VulkanCommandBuffer.h"
#include "VulkanContext.h"
#include "VulkanDevice.h"
#include "Algo/AllOf.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeRWLock.h"

static int32 GVulkanShaderBundlesMaxShadersPerSet = 4096;
static FAutoConsoleVariableRef CVarVulkanShaderBundlesMaxShadersPerSet(
	TEXT("r.Vulkan.ShaderBundles.MaxShadersPerSet"),
	GVulkanShaderBundlesMaxShadersPerSet,
	TEXT("Maximum number of shader objects in an indirect execution set, bundle records using shaders beyond it are emulated (default: 4096)."),
	ECVF_ReadOnly
);

// Preprocess memory is sub-allocated from blocks of at least this size
static constexpr VkDeviceSize GVulkanPreprocessBlockSize = 4 * 1024 * 1024;

FVulkanGeneratedCommandsManager::FVulkanGeneratedCommandsManager(FVulkanDevice& InDevice)
	: Device(InDevice)
{
	// Graphics sequences push the VS/MS and PS stage blocks with a single token
	check(FVulkanBindlessDescriptorManager::GetBindingPushDataOffset(SF_Mesh, 0) == FVulkanBindlessDescriptorManager::GetBindingPushDataOffset(SF_Vertex, 0));
	check(FVulkanBindlessDescriptorManager::GetBindingPushDataOffset(SF_Pixel, 0) == FVulkanBindlessDescriptorManager::GetBindingPushDataOffset(SF_Vertex, 0) + StageBlockSize);

	const VkPhysicalDeviceDeviceGeneratedCommandsPropertiesEXT& Properties = Device.GetOptionalExtensionProperties().DeviceGeneratedCommandsProperties;
	for (int32 ModeIndex = 0; ModeIndex < (int32)ERHIShaderBundleMode::MAX; ++ModeIndex)
	{
		const ERHIShaderBundleMode Mode = (ERHIShaderBundleMode)ModeIndex;

		// Graphics records draw with COUNT tokens reading the record argument buffer
		const bool bSupported = VKHasAllFlags(Properties.supportedIndirectCommandsShaderStagesShaderBinding, GetModeStages(Mode)) &&
			((Mode == ERHIShaderBundleMode::CS) || Properties.deviceGeneratedCommandsMultiDrawIndirectCount) &&
			((Mode != ERHIShaderBundleMode::MSPS) || Device.GetOptionalExtensions().HasEXTMeshShader);

		if (bSupported)
		{
			CreateCommandsLayout(Mode);
		}
	}
}

FVulkanGeneratedCommandsManager::~FVulkanGeneratedCommandsManager()
{
	for (const TPair<FExecutionSetKey, TUniquePtr<FExecutionSet>>& Pair : ExecutionSets)
	{
		VulkanRHI::vkDestroyIndirectExecutionSetEXT(Device.GetHandle(), Pair.Value->Handle, VULKAN_CPU_ALLOCATOR);
	}

	for (VkIndirectCommandsLayoutEXT CommandsLayout : CommandsLayouts)
	{
		if (CommandsLayout != VK_NULL_HANDLE)
		{
			VulkanRHI::vkDestroyIndirectCommandsLayoutEXT(Device.GetHandle(), CommandsLayout, VULKAN_CPU_ALLOCATOR);
		}
	}

	for (FPreprocessBlock* Block : AvailablePreprocessBlocks)
	{
		DestroyPreprocessBlock(Block);
	}
	for (FPreprocessBlock* Block : BusyPreprocessBlocks)
	{
		DestroyPreprocessBlock(Block);
	}
	if (CurrentPreprocessBlock)
	{
		DestroyPreprocessBlock(CurrentPreprocessBlock);
	}
}

bool FVulkanGeneratedCommandsManager::SupportsMode(ERHIShaderBundleMode Mode) const
{
	return CommandsLayouts[(int32)Mode] != VK_NULL_HANDLE;
}

VkShaderStageFlags FVulkanGeneratedCommandsManager::GetModeStages(ERHIShaderBundleMode Mode)
{
	switch (Mode)
	{
	case ERHIShaderBundleMode::MSPS:
		return VK_SHADER_STAGE_MESH_BIT_EXT | VK_SHADER_STAGE_FRAGMENT_BIT;
	case ERHIShaderBundleMode::VSPS:
		return VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
	default:
		return VK_SHADER_STAGE_COMPUTE_BIT;
	}
}

void FVulkanGeneratedCommandsManager::CreateCommandsLayout(ERHIShaderBundleMode Mode)
{
	const bool bCompute = (Mode == ERHIShaderBundleMode::CS);
	const VkShaderStageFlags Stages = GetModeStages(Mode);

	const VkIndirectCommandsExecutionSetTokenEXT ExecutionSetToken = {
		.type = VK_INDIRECT_EXECUTION_SET_INFO_TYPE_SHADER_OBJECTS_EXT,
		.shaderStages = Stages
	};

	const VkIndirectCommandsPushConstantTokenEXT PushDataToken = {
		.updateRange = {
			.stageFlags = VK_SHADER_STAGE_ALL,
			.offset = FVulkanBindlessDescriptorManager::GetBindingPushDataOffset(bCompute ? SF_Compute : SF_Vertex, 0),
			.size = (bCompute ? 1u : 2u) * StageBlockSize
		}
	};

	VkIndirectCommandsTokenTypeEXT ActionTokenType;
	switch (Mode)
	{
	case ERHIShaderBundleMode::MSPS:
		ActionTokenType = VK_INDIRECT_COMMANDS_TOKEN_TYPE_DRAW_MESH_TASKS_COUNT_EXT;
		break;
	case ERHIShaderBundleMode::VSPS:
		ActionTokenType = VK_INDIRECT_COMMANDS_TOKEN_TYPE_DRAW_COUNT_EXT;
		break;
	default:
		ActionTokenType = VK_INDIRECT_COMMANDS_TOKEN_TYPE_DISPATCH_EXT;
		break;
	}

	const VkIndirectCommandsLayoutTokenEXT Tokens[] = {
		{
			.sType = VK_STRUCTURE_TYPE_INDIRECT_COMMANDS_LAYOUT_TOKEN_EXT,
			.pNext = nullptr,
			.type = VK_INDIRECT_COMMANDS_TOKEN_TYPE_EXECUTION_SET_EXT,
			.data = { .pExecutionSet = &ExecutionSetToken },
			.offset = 0
		},
		{
			.sType = VK_STRUCTURE_TYPE_INDIRECT_COMMANDS_LAYOUT_TOKEN_EXT,
			.pNext = nullptr,
			.type = VK_INDIRECT_COMMANDS_TOKEN_TYPE_PUSH_DATA_EXT,
			.data = { .pPushConstant = &PushDataToken },
			.offset = bCompute ? ComputeStageBlockOffset : GraphicsStageBlocksOffset
		},
		{
			.sType = VK_STRUCTURE_TYPE_INDIRECT_COMMANDS_LAYOUT_TOKEN_EXT,
			.pNext = nullptr,
			.type = ActionTokenType,
			.data = {},
			.offset = bCompute ? ComputeDispatchOffset : GraphicsDrawOffset
		}
	};

	// Bundle records have no ordering guarantees
	const VkIndirectCommandsLayoutCreateInfoEXT CreateInfo = {
		.sType = VK_STRUCTURE_TYPE_INDIRECT_COMMANDS_LAYOUT_CREATE_INFO_EXT,
		.pNext = nullptr,
		.flags = bCompute ? 0u : (VkIndirectCommandsLayoutUsageFlagsEXT)VK_INDIRECT_COMMANDS_LAYOUT_USAGE_UNORDERED_SEQUENCES_BIT_EXT,
		.shaderStages = Stages,
		.indirectStride = bCompute ? ComputeSequenceStride : GraphicsSequenceStride,
		.pipelineLayout = VK_NULL_HANDLE,
		.tokenCount = UE_ARRAY_COUNT(Tokens),
		.pTokens = Tokens
	};
	VERIFYVULKANRESULT(VulkanRHI::vkCreateIndirectCommandsLayoutEXT(Device.GetHandle(), &CreateInfo, VULKAN_CPU_ALLOCATOR, &CommandsLayouts[(int32)Mode]));
}

FVulkanGeneratedCommandsManager::FExecutionSet* FVulkanGeneratedCommandsManager::CreateExecutionSet(const FExecutionSetKey& Key, TConstArrayView<FStageShader> StageShaders, TConstArrayView<VkShaderEXT> ShaderObjects)
{
	const VkPhysicalDeviceDeviceGeneratedCommandsPropertiesEXT& Properties = Device.GetOptionalExtensionProperties().DeviceGeneratedCommandsProperties;

	TUniquePtr<FExecutionSet> ExecutionSet = MakeUnique<FExecutionSet>();
	ExecutionSet->MaxShaderCount = (uint32)FMath::Clamp<int64>(GVulkanShaderBundlesMaxShadersPerSet, ShaderObjects.Num(), Properties.maxIndirectShaderObjectCount);
	ExecutionSet->CreationInitialShaderObjects.Append(ShaderObjects.GetData(), ShaderObjects.Num());

	// Shaders using descriptor heaps have no set layouts or push constant ranges to declare
	ExecutionSet->ShaderInfo = {
		.sType = VK_STRUCTURE_TYPE_INDIRECT_EXECUTION_SET_SHADER_INFO_EXT,
		.pNext = nullptr,
		.shaderCount = (uint32)ExecutionSet->CreationInitialShaderObjects.Num(),
		.pInitialShaders = ExecutionSet->CreationInitialShaderObjects.GetData(),
		.pSetLayoutInfos = nullptr,
		.maxShaderCount = ExecutionSet->MaxShaderCount,
		.pushConstantRangeCount = 0,
		.pPushConstantRanges = nullptr
	};

	const VkIndirectExecutionSetCreateInfoEXT CreateInfo = {
		.sType = VK_STRUCTURE_TYPE_INDIRECT_EXECUTION_SET_CREATE_INFO_EXT,
		.pNext = nullptr,
		.type = VK_INDIRECT_EXECUTION_SET_INFO_TYPE_SHADER_OBJECTS_EXT,
		.info = { .pShaderInfo = &ExecutionSet->ShaderInfo }
	};
	VERIFYVULKANRESULT(VulkanRHI::vkCreateIndirectExecutionSetEXT(Device.GetHandle(), &CreateInfo, VULKAN_CPU_ALLOCATOR, &ExecutionSet->Handle));

	// The initial shaders take the first slots
	VkShaderStageFlags RemainingStages = Key.Stages;
	for (int32 StageIndex = 0; StageIndex < StageShaders.Num(); ++StageIndex)
	{
		ExecutionSet->InitialShaders.Add(StageShaders[StageIndex].Shader);
		ExecutionSet->InitialSpecializationHashes.Add(StageShaders[StageIndex].SpecializationHash);
		ExecutionSet->InitialShaderStages.Add((VkShaderStageFlagBits)(1u << FMath::CountTrailingZeros(RemainingStages)));
		ExecutionSet->Slots.Add(ShaderObjects[StageIndex], (uint32)StageIndex);
		RemainingStages &= RemainingStages - 1;
	}
	ExecutionSet->NumAllocatedSlots = (uint32)ShaderObjects.Num();
	ExecutionSet->FillerShaderObject = ShaderObjects[0];

	return ExecutionSets.Add(Key, MoveTemp(ExecutionSet)).Get();
}

void FVulkanGeneratedCommandsManager::UpdateExecutionSet(FExecutionSet& ExecutionSet, TConstArrayView<VkWriteIndirectExecutionSetShaderEXT> Writes)
{
	VulkanRHI::vkUpdateIndirectExecutionSetShaderEXT(Device.GetHandle(), ExecutionSet.Handle, Writes.Num(), Writes.GetData());
	ExecutionSet.PreprocessRequirements.Empty();
}

bool FVulkanGeneratedCommandsManager::FindOrAddShaders(const FExecutionSetKey& Key, TConstArrayView<FStageShader> StageShaders, TArrayView<uint32> OutSlots)
{
	check((StageShaders.Num() == FMath::CountBits(Key.Stages)) && (OutSlots.Num() == StageShaders.Num()));

	TArray<VkShaderEXT, TInlineAllocator<2>> ShaderObjects;
	for (const FStageShader& StageShader : StageShaders)
	{
		StageShader.Shader->WaitForAsyncCompile();
		const VkShaderEXT ShaderObject = StageShader.Shader->GetShaderObject(StageShader.SpecializationHash);
		if (ShaderObject == VK_NULL_HANDLE)
		{
			return false;
		}
		ShaderObjects.Add(ShaderObject);
	}

	FWriteScopeLock ScopeLock(ExecutionSetLock);

	TUniquePtr<FExecutionSet>* ExistingExecutionSet = ExecutionSets.Find(Key);
	FExecutionSet& ExecutionSet = ExistingExecutionSet ? **ExistingExecutionSet : *CreateExecutionSet(Key, StageShaders, ShaderObjects);

	TArray<VkWriteIndirectExecutionSetShaderEXT, TInlineAllocator<2>> Writes;
	for (int32 StageIndex = 0; StageIndex < ShaderObjects.Num(); ++StageIndex)
	{
		if (const uint32* ExistingSlot = ExecutionSet.Slots.Find(ShaderObjects[StageIndex]))
		{
			OutSlots[StageIndex] = *ExistingSlot;
			continue;
		}

		uint32 Slot;
		if (ExecutionSet.FreeSlots.Num() > 0)
		{
			Slot = ExecutionSet.FreeSlots.Pop(EAllowShrinking::No);
		}
		else if (ExecutionSet.NumAllocatedSlots < ExecutionSet.MaxShaderCount)
		{
			Slot = ExecutionSet.NumAllocatedSlots++;
		}
		else
		{
			// Don't keep the slots of the other stages, the record won't use them
			for (const VkWriteIndirectExecutionSetShaderEXT& Write : Writes)
			{
				ExecutionSet.Slots.Remove(Write.shader);
				ExecutionSet.FreeSlots.Add(Write.index);
			}
			return false;
		}

		ExecutionSet.Slots.Add(ShaderObjects[StageIndex], Slot);
		OutSlots[StageIndex] = Slot;

		// Free slots were last used by shader objects the GPU is done with
		Writes.Add({
			.sType = VK_STRUCTURE_TYPE_WRITE_INDIRECT_EXECUTION_SET_SHADER_EXT,
			.pNext = nullptr,
			.index = Slot,
			.shader = ShaderObjects[StageIndex]
		});
	}

	if (Writes.Num() > 0)
	{
		UpdateExecutionSet(ExecutionSet, Writes);
	}
	return true;
}

void FVulkanGeneratedCommandsManager::BindInitialShaders(const FExecutionSet& ExecutionSet, VkShaderStageFlags Stages, FVulkanCommandBuffer& CommandBuffer)
{
	check(ExecutionSet.InitialShaders.Num() > 0 && ExecutionSet.InitialShaders[0].IsValid());

	if (Stages == VK_SHADER_STAGE_COMPUTE_BIT)
	{
		CommandBuffer.BindComputeShaderObject(ExecutionSet.InitialShaders[0].GetReference(), ExecutionSet.InitialSpecializationHashes[0]);
		return;
	}

	// Same stage order as graphics pipelines bind their shader objects, the fragment stage last
	TArray<VkShaderEXT, TInlineAllocator<2>> ShaderObjects;
	TArray<VkShaderStageFlagBits, TInlineAllocator<2>> ShaderStages;
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		for (int32 StageIndex = 0; StageIndex < ExecutionSet.InitialShaders.Num(); ++StageIndex)
		{
			const bool bFragment = (ExecutionSet.InitialShaderStages[StageIndex] == VK_SHADER_STAGE_FRAGMENT_BIT);
			if (bFragment == (Pass == 1))
			{
				ShaderObjects.Add(ExecutionSet.InitialShaders[StageIndex]->GetShaderObject(ExecutionSet.InitialSpecializationHashes[StageIndex]));
				ShaderStages.Add(ExecutionSet.InitialShaderStages[StageIndex]);
			}
		}
	}
	CommandBuffer.BindGraphicsShaderObjects(ShaderObjects, ShaderStages);
}

bool FVulkanGeneratedCommandsManager::ExecuteGeneratedCommands(FVulkanContextCommon& Context, const FExecutionSetKey& Key, ERHIShaderBundleMode Mode, VkDeviceAddress StreamAddress, uint32 NumSequences)
{
	// Held until the execute is recorded, the preprocess requirements must match the set's contents
	FReadScopeLock ScopeLock(ExecutionSetLock);

	FExecutionSet& ExecutionSet = *ExecutionSets.FindChecked(Key);
	const VkMemoryRequirements Requirements = GetPreprocessRequirements(ExecutionSet, Mode, NumSequences);

	VkDeviceAddress PreprocessAddress = 0;
	if (Requirements.size > 0)
	{
		PreprocessAddress = AllocPreprocessMemory(Context, Requirements);
		if (PreprocessAddress == 0)
		{
			return false;
		}
	}

	FVulkanCommandBuffer& CommandBuffer = Context.GetCommandBuffer();
	BindInitialShaders(ExecutionSet, Key.Stages, CommandBuffer);

	const bool bCompute = (Mode == ERHIShaderBundleMode::CS);
	const VkGeneratedCommandsInfoEXT GeneratedCommandsInfo = {
		.sType = VK_STRUCTURE_TYPE_GENERATED_COMMANDS_INFO_EXT,
		.pNext = nullptr,
		.shaderStages = Key.Stages,
		.indirectExecutionSet = ExecutionSet.Handle,
		.indirectCommandsLayout = CommandsLayouts[(int32)Mode],
		.indirectAddress = StreamAddress,
		.indirectAddressSize = NumSequences * (bCompute ? ComputeSequenceStride : GraphicsSequenceStride),
		.preprocessAddress = PreprocessAddress,
		.preprocessSize = Requirements.size,
		.maxSequenceCount = NumSequences,
		.sequenceCountAddress = 0,
		.maxDrawCount = bCompute ? 0u : 1u
	};
	VulkanRHI::vkCmdExecuteGeneratedCommandsEXT(CommandBuffer.GetHandle(), VK_FALSE, &GeneratedCommandsInfo);
	return true;
}

void FVulkanGeneratedCommandsManager::OnShaderObjectDestroyed(VkShaderEXT ShaderObject)
{
	FWriteScopeLock ScopeLock(ExecutionSetLock);

	// A shader object can be in several sets, a pixel shader used by MSPS and VSPS bundles for instance
	for (const TPair<FExecutionSetKey, TUniquePtr<FExecutionSet>>& Pair : ExecutionSets)
	{
		FExecutionSet& ExecutionSet = *Pair.Value;

		uint32 Slot;
		if (!ExecutionSet.Slots.RemoveAndCopyValue(ShaderObject, Slot))
		{
			continue;
		}

		if (Slot < (uint32)ExecutionSet.InitialShaders.Num())
		{
			// Initial shaders are only destroyed once ReleaseInitialShaders() was called
			ExecutionSet.FillerShaderObject = VK_NULL_HANDLE;
			continue;
		}

		if (ExecutionSet.FillerShaderObject != VK_NULL_HANDLE)
		{
			// Keep the slot pointing at a live shader object until it's reused
			const VkWriteIndirectExecutionSetShaderEXT Write = {
				.sType = VK_STRUCTURE_TYPE_WRITE_INDIRECT_EXECUTION_SET_SHADER_EXT,
				.pNext = nullptr,
				.index = Slot,
				.shader = ExecutionSet.FillerShaderObject
			};
			UpdateExecutionSet(ExecutionSet, MakeConstArrayView(&Write, 1));
		}

		ExecutionSet.FreeSlots.Add(Slot);
	}
}

void FVulkanGeneratedCommandsManager::ReleaseInitialShaders()
{
	FWriteScopeLock ScopeLock(ExecutionSetLock);

	for (const TPair<FExecutionSetKey, TUniquePtr<FExecutionSet>>& Pair : ExecutionSets)
	{
		for (TRefCountPtr<FVulkanShader>& InitialShader : Pair.Value->InitialShaders)
		{
			InitialShader = nullptr;
		}
	}
}

VkMemoryRequirements FVulkanGeneratedCommandsManager::GetPreprocessRequirements(FExecutionSet& ExecutionSet, ERHIShaderBundleMode Mode, uint32 MaxSequenceCount)
{
	// Requirements grow with the sequence count, rounding it up lets executes of similar sizes share them
	const FPreprocessRequirementsKey RequirementsKey = {
		.Mode = Mode,
		.SequenceCount = FMath::RoundUpToPowerOfTwo(FMath::Max(MaxSequenceCount, 1u))
	};

	FScopeLock ScopeLock(&RequirementsLock);

	if (const VkMemoryRequirements* ExistingRequirements = ExecutionSet.PreprocessRequirements.Find(RequirementsKey))
	{
		return *ExistingRequirements;
	}

	// Graphics sequences draw once with their COUNT token
	const VkGeneratedCommandsMemoryRequirementsInfoEXT RequirementsInfo = {
		.sType = VK_STRUCTURE_TYPE_GENERATED_COMMANDS_MEMORY_REQUIREMENTS_INFO_EXT,
		.pNext = nullptr,
		.indirectExecutionSet = ExecutionSet.Handle,
		.indirectCommandsLayout = CommandsLayouts[(int32)Mode],
		.maxSequenceCount = RequirementsKey.SequenceCount,
		.maxDrawCount = (Mode == ERHIShaderBundleMode::CS) ? 0u : 1u
	};

	VkMemoryRequirements2 Requirements;
	ZeroVulkanStruct(Requirements, VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2);
	VulkanRHI::vkGetGeneratedCommandsMemoryRequirementsEXT(Device.GetHandle(), &RequirementsInfo, &Requirements);

	// Drivers without preprocessing can report zero sizes along with zero alignments and memory types
	Requirements.memoryRequirements.alignment = FMath::Max<VkDeviceSize>(Requirements.memoryRequirements.alignment, 1);

	return ExecutionSet.PreprocessRequirements.Add(RequirementsKey, Requirements.memoryRequirements);
}

FVulkanGeneratedCommandsManager::FPreprocessBlock* FVulkanGeneratedCommandsManager::CreatePreprocessBlock(const VkMemoryRequirements& Requirements)
{
	const VkDeviceSize BlockSize = FMath::Max(GVulkanPreprocessBlockSize, Align(Requirements.size, Requirements.alignment));

	// The preprocess usage only exists as a VkBufferUsageFlags2 bit
	const VkBufferUsageFlags2CreateInfoKHR BufferUsage = {
		.sType = VK_STRUCTURE_TYPE_BUFFER_USAGE_FLAGS_2_CREATE_INFO_KHR,
		.pNext = nullptr,
		.usage = VK_BUFFER_USAGE_2_PREPROCESS_BUFFER_BIT_EXT | VK_BUFFER_USAGE_2_SHADER_DEVICE_ADDRESS_BIT_KHR
	};

	const VkBufferCreateInfo BufferCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
		.pNext = &BufferUsage,
		.flags = 0,
		.size = BlockSize,
		.usage = 0,
		.sharingMode = VK_SHARING_MODE_EXCLUSIVE,
		.queueFamilyIndexCount = 0,
		.pQueueFamilyIndices = nullptr
	};

	FPreprocessBlock* Block = new FPreprocessBlock;
	VERIFYVULKANRESULT(VulkanRHI::vkCreateBuffer(Device.GetHandle(), &BufferCreateInfo, VULKAN_CPU_ALLOCATOR, &Block->Buffer));

	VkMemoryRequirements BufferRequirements;
	VulkanRHI::vkGetBufferMemoryRequirements(Device.GetHandle(), Block->Buffer, &BufferRequirements);

	const uint32 MemoryTypeBits = BufferRequirements.memoryTypeBits & Requirements.memoryTypeBits;
	Block->Memory = Device.GetDeviceMemoryManager().Alloc(true, BufferRequirements.size, MemoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, nullptr, VULKAN_MEMORY_HIGHEST_PRIORITY, false, __FILE__, __LINE__);
	if (Block->Memory == nullptr)
	{
		VulkanRHI::vkDestroyBuffer(Device.GetHandle(), Block->Buffer, VULKAN_CPU_ALLOCATOR);
		delete Block;
		return nullptr;
	}
	VERIFYVULKANRESULT(VulkanRHI::vkBindBufferMemory(Device.GetHandle(), Block->Buffer, Block->Memory->GetHandle(), 0));

	VkBufferDeviceAddressInfo AddressInfo;
	ZeroVulkanStruct(AddressInfo, VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO);
	AddressInfo.buffer = Block->Buffer;
	Block->Address = VulkanRHI::vkGetBufferDeviceAddressKHR(Device.GetHandle(), &AddressInfo);
	Block->Size = BlockSize;

	return Block;
}

void FVulkanGeneratedCommandsManager::DestroyPreprocessBlock(FPreprocessBlock* Block)
{
	VulkanRHI::vkDestroyBuffer(Device.GetHandle(), Block->Buffer, VULKAN_CPU_ALLOCATOR);
	Device.GetDeviceMemoryManager().Free(Block->Memory);
	delete Block;
}

VkDeviceAddress FVulkanGeneratedCommandsManager::AllocPreprocessMemory(FVulkanContextCommon& Context, const VkMemoryRequirements& Requirements)
{
	check(Requirements.size > 0);
	if (Requirements.memoryTypeBits == 0)
	{
		return 0;
	}

	FScopeLock ScopeLock(&PreprocessLock);

	auto TryAlloc = [&Context, &Requirements](FPreprocessBlock* Block) -> VkDeviceAddress
	{
		if ((Requirements.memoryTypeBits & (1u << Block->Memory->GetMemoryTypeIndex())) == 0)
		{
			return 0;
		}

		const VkDeviceAddress Address = Align(Block->Address + Block->Offset, Requirements.alignment);
		const VkDeviceSize EndOffset = (Address - Block->Address) + Requirements.size;
		if (EndOffset > Block->Size)
		{
			return 0;
		}

		Block->Offset = EndOffset;
		Block->SyncPoints.AddUnique(Context.GetContextSyncPoint());
		return Address;
	};

	if (CurrentPreprocessBlock)
	{
		if (const VkDeviceAddress Address = TryAlloc(CurrentPreprocessBlock))
		{
			return Address;
		}

		BusyPreprocessBlocks.Add(CurrentPreprocessBlock);
		CurrentPreprocessBlock = nullptr;
	}

	for (int32 Index = 0; Index < AvailablePreprocessBlocks.Num(); ++Index)
	{
		if (const VkDeviceAddress Address = TryAlloc(AvailablePreprocessBlocks[Index]))
		{
			CurrentPreprocessBlock = AvailablePreprocessBlocks[Index];
			AvailablePreprocessBlocks.RemoveAtSwap(Index, EAllowShrinking::No);
			return Address;
		}
	}

	CurrentPreprocessBlock = CreatePreprocessBlock(Requirements);
	return CurrentPreprocessBlock ? TryAlloc(CurrentPreprocessBlock) : 0;
}

void FVulkanGeneratedCommandsManager::UpdatePreprocessBlocks()
{
	FScopeLock ScopeLock(&PreprocessLock);

	for (int32 Index = BusyPreprocessBlocks.Num() - 1; Index >= 0; --Index)
	{
		FPreprocessBlock* Block = BusyPreprocessBlocks[Index];
		if (Algo::AllOf(Block->SyncPoints, [](const FVulkanSyncPointRef& SyncPoint) { return SyncPoint->IsComplete(); }))
		{
			Block->SyncPoints.Empty();
			Block->Offset = 0;
			BusyPreprocessBlocks.RemoveAtSwap(Index, EAllowShrinking::No);
			AvailablePreprocessBlocks.Add(Block);
		}
	}
}
