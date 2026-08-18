// Copyright Epic Games, Inc. All Rights Reserved.

#include "VulkanRHIPrivate.h"
#include "VulkanShaderObjectManager.h"
#include "VulkanResources.h"
#include "VulkanDevice.h"
#include "VulkanPipeline.h"
#include "VulkanBindlessDescriptorManager.h"


static int32 GShaderObjectAllowAsyncCompilation = 1;
FAutoConsoleVariableRef CVarVulkanShaderObjectAllowAsyncCompilation(
	TEXT("r.Vulkan.ShaderObject.AsyncCompilation"),
	GShaderObjectAllowAsyncCompilation,
	TEXT("If enabled, ShaderObjects will be compiled in async tasks. (default: 1)"),
	ECVF_ReadOnly
);

static int32 GShaderObjectAllowLinkedShaders = 2;
FAutoConsoleVariableRef CVarVulkanShaderObjectAllowLinkedShaders(
	TEXT("r.Vulkan.ShaderObject.LinkedShaders"),
	GShaderObjectAllowLinkedShaders,
	TEXT("Selects which graphic pipeline state objects will get linked shader objects:\n")
	TEXT("0: Disabled, never link shader objects\n")
	TEXT("1: All, always link shader objects\n")
	TEXT("2: Skip Precached, do not link shader objects for precached pipelines (default)\n"),
	ECVF_ReadOnly
);
bool FVulkanShaderObjectManager::ShouldLinkShaderObjects(FGraphicsPipelineStateInitializer::EPSOPrecacheCompileType PSOCompileType)
{
	if (GShaderObjectAllowLinkedShaders == 0)
	{
		return false;
	}
	else if (GShaderObjectAllowLinkedShaders == 1)
	{
		return true;
	}
	else
	{
		return PSOCompileType == FGraphicsPipelineStateInitializer::EPSOPrecacheCompileType::NotSet;
	}
}


FVulkanShaderObjectManager::FVulkanShaderObjectManager(FVulkanDevice& InDevice)
	: Device(InDevice)
{
}

FVulkanShaderObjectManager::~FVulkanShaderObjectManager()
{
	// Move pending async jobs into an array we won't need to lock, and wait for them to complete
	TArray<TRefCountPtr<FVulkanShader>> ShaderArray;
	{
		FScopeLock ScopeLock(&AsyncTaskLock);
		ShaderArray = AsyncTasks.Array();
		AsyncTasks.Empty();
	}
	for (TRefCountPtr<FVulkanShader>& ShaderRef : ShaderArray)
	{
		if (ShaderRef->AsyncCompileTask.IsValid() && !ShaderRef->AsyncCompileTask->IsComplete())
		{
			ShaderRef->AsyncCompileTask->Wait();
		}
	}

	// Wait for low priority linking tasks
	if (LastLinkedShaderTask.IsValid() && !LastLinkedShaderTask->IsComplete())
	{
		LastLinkedShaderTask->Wait();
	}
}

static VkShaderStageFlags GetPossibleNextStages(FVulkanDevice& Device, VkShaderStageFlagBits Stage)
{
	switch (Stage)
	{
	case VK_SHADER_STAGE_VERTEX_BIT:
		return Device.GetPhysicalDeviceFeatures().Core_1_0.geometryShader ?
			VK_SHADER_STAGE_GEOMETRY_BIT | VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_FRAGMENT_BIT;

	case VK_SHADER_STAGE_GEOMETRY_BIT: 
	case VK_SHADER_STAGE_MESH_BIT_EXT:
		return VK_SHADER_STAGE_FRAGMENT_BIT;

	case VK_SHADER_STAGE_TASK_BIT_EXT:
		return VK_SHADER_STAGE_MESH_BIT_EXT;

	case VK_SHADER_STAGE_FRAGMENT_BIT:
	case VK_SHADER_STAGE_COMPUTE_BIT:
		return 0;
	}

	checkNoEntry();
	return 0;
}

void FVulkanShaderObjectManager::CreateShaderObject(FVulkanShader& VulkanShader)
{
	if (GShaderObjectAllowAsyncCompilation)
	{
		FScopeLock ScopeLock(&AsyncTaskLock);
		VulkanShader.AsyncCompileTask = FFunctionGraphTask::CreateAndDispatchWhenReady([ShaderObjectManager = this, &VulkanShader]()
		{
			ShaderObjectManager->InternalCreateShaderObject(VulkanShader);
		});
		AsyncTasks.Emplace(&VulkanShader);
	}
	else
	{
		InternalCreateShaderObject(VulkanShader);
	}
}

void FVulkanShaderObjectManager::CreateSpecializedShaderObjects(VkShaderCreateInfoEXT& ShaderCreateInfo, FVulkanShader& Shader)
{
	const FSpecializationConstantData& SpecializationConstantData = Shader.GetCodeHeader().SpecializationConstantData;
	checkf(SpecializationConstantData.Values.Num() <= GMaxNumSpecializationConstants, TEXT("Too many specialization constants, need to increase GMaxNumSpecializationConstants."));

	// Create a pipeline for every possible combination of values
	TArray<int32> SpecValues;
	SpecValues.SetNumZeroed(SpecializationConstantData.Values.Num());
	const TFunction<void(int32)> ProcessDimension = [&](const int32 DimensionIndex)
	{
		for (int32 SpecIndex = 0; SpecIndex < SpecializationConstantData.Values[DimensionIndex].Num(); ++SpecIndex)
		{
			SpecValues[DimensionIndex] = SpecializationConstantData.Values[DimensionIndex][SpecIndex];

			if (DimensionIndex < SpecializationConstantData.Values.Num() - 1)
			{
				ProcessDimension(DimensionIndex + 1);
			}
			else
			{
				const VkSpecializationInfo SpecializationInfo = {
					.mapEntryCount = (uint32)SpecValues.Num(),
					.pMapEntries = GSpecializationMapEntries.GetData(),
					.dataSize = SpecValues.NumBytes(),
					.pData = SpecValues.GetData()
				};
				ShaderCreateInfo.pSpecializationInfo = &SpecializationInfo;

				VkShaderEXT SpecializedShaderObject = VK_NULL_HANDLE;
				VERIFYVULKANRESULT(VulkanRHI::vkCreateShadersEXT(Device.GetHandle(), 1, &ShaderCreateInfo, VULKAN_CPU_ALLOCATOR, &SpecializedShaderObject));

				const uint32 SpecConstHash = GetArrayHash(SpecValues.GetData(), SpecValues.Num());
				checkfSlow(!Shader.SpecializedShaderObjects.Contains(SpecConstHash), TEXT("Specialization constant hash collision!"));
				Shader.SpecializedShaderObjects.Add(SpecConstHash, SpecializedShaderObject);

				if (!Shader.GetCodeHeader().DebugName.IsEmpty())
				{
					VULKAN_SET_DEBUG_NAME(Device, VK_OBJECT_TYPE_SHADER_EXT, SpecializedShaderObject, TEXT("%s[%u]"), *Shader.GetCodeHeader().DebugName, SpecConstHash);
				}
			}
		}
	};
	ProcessDimension(0);

	ShaderCreateInfo.pSpecializationInfo = nullptr;
}


static void FillShaderCreateInfo(FVulkanDevice& Device, FVulkanShader& VulkanShader, FVulkanShader::FSpirvCode& SpirvCode,
	VkShaderCreateInfoEXT& OutShaderCreateInfo,
	ANSICHAR* OutEntryPoint,
	VkShaderDescriptorSetAndBindingMappingInfoEXT& OutBindingMappingInfo, 
	VkPipelineShaderStageRequiredSubgroupSizeCreateInfo& OutRequiredSubgroupSizeCreateInfo,
	const VkSpecializationInfo* SpecializationInfo)
{
	VulkanShader.GetEntryPoint(OutEntryPoint, 24);

	const VkShaderStageFlagBits Stage = UEFrequencyToVKStageBit(VulkanShader.Frequency);
	TConstArrayView<VkDescriptorSetLayout> DescriptorSetLayout = Device.GetBindlessDescriptorManager()->GetDescriptorSetLayouts();
	TConstArrayView<VkPushConstantRange> PushConstantRanges = Device.GetBindlessDescriptorManager()->GetPushConstantRanges();

	OutShaderCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_SHADER_CREATE_INFO_EXT,
		.pNext = nullptr,
		.flags = 0,
		.stage = Stage,
		.nextStage = GetPossibleNextStages(Device, Stage),
		.codeType = VK_SHADER_CODE_TYPE_SPIRV_EXT,
		.codeSize = (size_t)SpirvCode.GetCodeSizeInBytes(),
		.pCode = SpirvCode.GetCodeView().GetData(),
		.pName = OutEntryPoint,
		.setLayoutCount = (uint32)DescriptorSetLayout.Num(),
		.pSetLayouts = DescriptorSetLayout.GetData(),
		.pushConstantRangeCount = (uint32)PushConstantRanges.Num(),
		.pPushConstantRanges = PushConstantRanges.GetData(),
		.pSpecializationInfo = SpecializationInfo
	};

	if (Device.GetBindlessDescriptorManager()->UseDescriptorHeaps())
	{
		OutShaderCreateInfo.flags |= VK_SHADER_CREATE_DESCRIPTOR_HEAP_BIT_EXT;

		TConstArrayView<VkDescriptorSetAndBindingMappingEXT> BindingMappings = Device.GetBindlessDescriptorManager()->GetBindingMappings(VulkanShader.Frequency, (VulkanShader.GetCodeHeader().PackedGlobalsSize > 0));
		OutBindingMappingInfo = {
			.sType = VK_STRUCTURE_TYPE_SHADER_DESCRIPTOR_SET_AND_BINDING_MAPPING_INFO_EXT,
			.pNext = nullptr,
			.mappingCount = (uint32)BindingMappings.Num(),
			.pMappings = BindingMappings.GetData()
		};
		AddToPNext(OutShaderCreateInfo, OutBindingMappingInfo);
	}

	const uint32 WaveSize = VulkanShader.GetCodeHeader().WaveSize;
	if ((WaveSize > 0) && Device.GetOptionalExtensions().HasEXTSubgroupSizeControl)
	{
		const VkPhysicalDeviceSubgroupSizeControlPropertiesEXT& SubgroupSizeControlProperties = Device.GetOptionalExtensionProperties().SubgroupSizeControlProperties;
		const bool bSupportedStage = (VKHasAllFlags(SubgroupSizeControlProperties.requiredSubgroupSizeStages, Stage));
		const bool bSupportedSize = ((WaveSize >= SubgroupSizeControlProperties.minSubgroupSize) && (WaveSize <= SubgroupSizeControlProperties.maxSubgroupSize));
		if (bSupportedStage && bSupportedSize)
		{
			OutRequiredSubgroupSizeCreateInfo = {
				.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO,
				.pNext = nullptr,
				.requiredSubgroupSize = WaveSize
			};

			AddToPNext(OutShaderCreateInfo, OutRequiredSubgroupSizeCreateInfo);
		}
	}

	// :todo-jn: Could have a penalty, should narrow when it's applied
	if (GRHISupportsAttachmentVariableRateShading && (Stage == VK_SHADER_STAGE_FRAGMENT_BIT))
	{
		if (ValidateShadingRateDataType())
		{
			if (GRHIVariableRateShadingImageDataType == VRSImage_Palette)
			{
				OutShaderCreateInfo.flags |= VK_SHADER_CREATE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_EXT;
			}
			if (GRHIVariableRateShadingImageDataType == VRSImage_Fractional)
			{
				OutShaderCreateInfo.flags |= VK_SHADER_CREATE_FRAGMENT_DENSITY_MAP_ATTACHMENT_BIT_EXT;
			}
		}
	}
}

void FVulkanShaderObjectManager::InternalCreateShaderObject(FVulkanShader& VulkanShader)
{
	checkf(VulkanShader.UsesBindless(), TEXT("Shader Objects currently only supported in bindless."));

	VkShaderCreateInfoEXT ShaderCreateInfo;
	ANSICHAR EntryPoint[24];
	VkShaderDescriptorSetAndBindingMappingInfoEXT BindingMappingInfo;
	VkPipelineShaderStageRequiredSubgroupSizeCreateInfo RequiredSubgroupSizeCreateInfo;

	FVulkanShader::FSpirvCode SpirvCode = VulkanShader.GetSpirvCode();
	FillShaderCreateInfo(Device, VulkanShader, SpirvCode, ShaderCreateInfo, EntryPoint, BindingMappingInfo, RequiredSubgroupSizeCreateInfo, nullptr);

	// :todo-jn: Task shaders never used at the moment
	if (VulkanShader.Frequency == SF_Mesh)
	{
		ShaderCreateInfo.flags |= VK_SHADER_CREATE_NO_TASK_SHADER_BIT_EXT;
	}

	check((VulkanShader.ShaderObject == VK_NULL_HANDLE) && VulkanShader.SpecializedShaderObjects.IsEmpty());
	if (VulkanShader.GetCodeHeader().SpecializationConstantData.Values.IsEmpty())
	{
		VERIFYVULKANRESULT(VulkanRHI::vkCreateShadersEXT(Device.GetHandle(), 1, &ShaderCreateInfo, VULKAN_CPU_ALLOCATOR, &VulkanShader.ShaderObject));
		if (!VulkanShader.GetCodeHeader().DebugName.IsEmpty())
		{
			VULKAN_SET_DEBUG_NAME(Device, VK_OBJECT_TYPE_SHADER_EXT, VulkanShader.ShaderObject, TEXT("%s"), *VulkanShader.GetCodeHeader().DebugName);
		}
	}
	else
	{
		CreateSpecializedShaderObjects(ShaderCreateInfo, VulkanShader);
	}

	{
		FScopeLock ScopeLock(&AsyncTaskLock);
		AsyncTasks.Remove(&VulkanShader);
	}
}

void FVulkanShaderObjectManager::CreateLinkedShaderObjects(FVulkanGraphicsPipelineState& GraphicsPipelineState, FGraphicsPipelineStateInitializer::EPSOPrecacheCompileType PSOCompileType)
{
	if (!ShouldLinkShaderObjects(PSOCompileType))
	{
		return;
	}

	// Make sure we only queue once
	FVulkanGraphicsPipelineState::ELinkedShaderObjectState ExpectedState = FVulkanGraphicsPipelineState::ELinkedShaderObjectState::NotAvailable;
	if (!GraphicsPipelineState.LinkedShaderObjectState.compare_exchange_strong(ExpectedState, FVulkanGraphicsPipelineState::ELinkedShaderObjectState::Queued))
	{
		return;
	}

	// Keep resources alive for the duration of the async task
	TRefCountPtr<FVulkanGraphicsPipelineState> PipelineStateRef = &GraphicsPipelineState;

	// Optimized pipeline compiles run on background priority threads one at a time
	FScopeLock Lock(&LinkingTaskCS);
	FGraphEventArray Prerequisites;
	if (LastLinkedShaderTask.IsValid())
	{
		Prerequisites.Add(LastLinkedShaderTask);
	}
	FGraphEventRef NewTask = FFunctionGraphTask::CreateAndDispatchWhenReady(
		[PipelineStateRef = MoveTemp(PipelineStateRef), this]()
		{
			TStaticArray<FVulkanShader*, ShaderStage::NumGraphicsStages> ShaderArray = PipelineStateRef->GetShaderArray();

			constexpr uint32 MaxStages = ShaderStage::MaxActiveGraphicStages;
			TStaticArray<VkShaderCreateInfoEXT, MaxStages> ShaderCreateInfos;
			ANSICHAR EntryPoint[MaxStages * 24];
			TStaticArray<VkShaderDescriptorSetAndBindingMappingInfoEXT, MaxStages> BindingMappingInfos;
			TStaticArray<VkPipelineShaderStageRequiredSubgroupSizeCreateInfo, MaxStages> RequiredSubgroupSizeCreateInfos;
			TStaticArray<VkSpecializationInfo, MaxStages> SpecializationInfos;
			TArray<FVulkanShader::FSpirvCode, TInlineAllocator<MaxStages>> ShaderCode;
			uint32 StagesUsed = 0;

			auto SetStage = [&](ShaderStage::EStage Stage)
			{
				if (FVulkanShader* Shader = ShaderArray[Stage])
				{
					check(StagesUsed < MaxStages);

					const VkSpecializationInfo* SpecializationInfo = nullptr;
					if (PipelineStateRef->SpecializationConstants[Stage].Num())
					{
						checkf(PipelineStateRef->SpecializationConstants[Stage].Num() < GMaxNumSpecializationConstants,
							TEXT("Exceeded maximum number of specialization constants!  Raise GMaxNumSpecializationConstants."));
						SpecializationInfos[StagesUsed] = {
							.mapEntryCount = (uint32)PipelineStateRef->SpecializationConstants[Stage].Num(),
							.pMapEntries = GSpecializationMapEntries.GetData(),
							.dataSize = PipelineStateRef->SpecializationConstants[Stage].NumBytes(),
							.pData = PipelineStateRef->SpecializationConstants[Stage].GetData()
						};

						SpecializationInfo = &SpecializationInfos[StagesUsed];
					}

					ShaderCode.Add(Shader->GetSpirvCode());

					FillShaderCreateInfo(
						Device,
						*Shader,
						ShaderCode.Last(),
						ShaderCreateInfos[StagesUsed],
						&EntryPoint[StagesUsed * 24],
						BindingMappingInfos[StagesUsed],
						RequiredSubgroupSizeCreateInfos[StagesUsed],
						SpecializationInfo
					);

					ShaderCreateInfos[StagesUsed].flags |= VK_SHADER_CREATE_LINK_STAGE_BIT_EXT;

					if ((Stage == ShaderStage::Mesh) && !ShaderArray[ShaderStage::Task])
					{
						ShaderCreateInfos[StagesUsed].flags |= VK_SHADER_CREATE_NO_TASK_SHADER_BIT_EXT;
					}

					const bool bHasPixelShader = (ShaderArray[ShaderStage::Pixel] != nullptr);
					if (Stage == ShaderStage::Vertex)
					{
						if (ShaderArray[ShaderStage::Geometry])
						{
							ShaderCreateInfos[StagesUsed].nextStage = VK_SHADER_STAGE_GEOMETRY_BIT;
						}
						else if (!bHasPixelShader)
						{
							ShaderCreateInfos[StagesUsed].nextStage = 0;
						}
						else
						{
							ShaderCreateInfos[StagesUsed].nextStage = VK_SHADER_STAGE_FRAGMENT_BIT;
						}
					}
					else if (!bHasPixelShader && ((Stage == ShaderStage::Mesh) || (Stage == ShaderStage::Geometry)))
					{
						ShaderCreateInfos[StagesUsed].nextStage = 0;
					}

					StagesUsed++;
				}
			};

			SetStage(ShaderStage::Task);
			checkf(!ShaderArray[ShaderStage::Task] || ShaderArray[ShaderStage::Mesh], TEXT("Task shader without mesh shader in pipeline state!"));
			SetStage(ShaderStage::Mesh);

			SetStage(ShaderStage::Vertex);
			SetStage(ShaderStage::Geometry);
			SetStage(ShaderStage::Pixel);

			check(PipelineStateRef->ShaderObjects.IsEmpty());
			PipelineStateRef->ShaderObjects.SetNum(StagesUsed);
			VERIFYVULKANRESULT(VulkanRHI::vkCreateShadersEXT(Device.GetHandle(), StagesUsed, ShaderCreateInfos.GetData(), VULKAN_CPU_ALLOCATOR, PipelineStateRef->ShaderObjects.GetData()));

			// Create an array of stage flags to accelerate binding
			PipelineStateRef->ShaderObjectStages.SetNum(StagesUsed);
			for (uint32 StagesIndex = 0; StagesIndex < StagesUsed; ++StagesIndex)
			{
				PipelineStateRef->ShaderObjectStages[StagesIndex] = ShaderCreateInfos[StagesIndex].stage;
			}

			// Indicate that this pipeline can start using linked shader objects
			PipelineStateRef->LinkedShaderObjectState = FVulkanGraphicsPipelineState::ELinkedShaderObjectState::Available;

			// :todo-jn: send to cache

		}, TStatId(), &Prerequisites, ENamedThreads::AnyBackgroundThreadNormalTask);


	LastLinkedShaderTask = NewTask;
}

