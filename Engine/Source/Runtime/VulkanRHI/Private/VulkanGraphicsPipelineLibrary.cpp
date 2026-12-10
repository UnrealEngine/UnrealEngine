// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	VulkanGraphicsPipelineLibrary.cpp: VK_EXT_graphics_pipeline_library code paths.
=============================================================================*/

#include "VulkanGraphicsPipelineLibrary.h"
#include "VulkanRHIPrivate.h"
#include "VulkanDevice.h"
#include "VulkanPipeline.h"
#include "VulkanBindlessDescriptorManager.h"
#include "Misc/ScopeExit.h"
#include "Misc/StringBuilder.h"
#include "GlobalShader.h"  // For FNullPS

static TAutoConsoleVariable<int32> GVulkanGraphicPipelineLibraryLinkingModeCvar(
	TEXT("r.Vulkan.GraphicPipelineLibrary.LinkingMode"),
	2,
	TEXT("0 to disable link time optimization (faster on CPU, slower on GPU).\n")
	TEXT("1 to enable link time optimization (slower on CPU, faster on GPU).\n")
	TEXT("2 to create unoptimized pipeline on first use, but replace it eventually with optimized pipeline. (default)\n"),
	ECVF_ReadOnly
);

static int32 GVulkanGraphicPipelineLibraryCacheMode = (int32)EVulkanPipelineCacheMode::Disabled;
static FAutoConsoleVariableRef GVulkanGraphicPipelineLibraryCacheModeCVar(
	TEXT("r.Vulkan.GraphicPipelineLibrary.CacheMode"),
	GVulkanGraphicPipelineLibraryCacheMode,
	TEXT("Selects which pipelines of the graphics pipeline library code paths are cached to disk.\n")
	TEXT("The caching method is selected with r.Vulkan.GraphicPipelineLibrary.CachePreference.\n")
	TEXT("0: Disabled, nothing is cached (default)\n")
	TEXT("1: Cache everything: shader libraries, optimized graphics pipelines and compute pipelines\n")
	TEXT("2: Cache the shader libraries only (includes compute shaders)\n")
	TEXT("3: Cache the complete pipelines only: fully optimized graphics and compute"),
	ECVF_ReadOnly
);

static int32 GVulkanGraphicPipelineLibraryCachePreference = (int32)EVulkanPipelineCacheMethod::PipelineCache;
static FAutoConsoleVariableRef GVulkanGraphicPipelineLibraryCachePreferenceCVar(
	TEXT("r.Vulkan.GraphicPipelineLibrary.CachePreference"),
	GVulkanGraphicPipelineLibraryCachePreference,
	TEXT("Selects the method used to cache the pipelines selected with r.Vulkan.GraphicPipelineLibrary.CacheMode. A single method is used at a time.\n")
	TEXT("0: None, nothing is cached\n")
	TEXT("1: PipelineCache, pipelines are cached in VkPipelineCache objects (default)\n")
	TEXT("2: PipelineBinary, pipelines are cached with VK_KHR_pipeline_binary. VkPipelineCache objects are used instead on devices that can't use pipeline binaries."),
	ECVF_ReadOnly
);

DECLARE_CYCLE_STAT(TEXT("PreRaster Lib Time"), STAT_VulkanGPLPreRasterTime, STATGROUP_VulkanGraphicPipelineLibs);
DECLARE_CYCLE_STAT(TEXT("Fragment Lib Time"), STAT_VulkanGPLFragmentTime, STATGROUP_VulkanGraphicPipelineLibs);
DECLARE_CYCLE_STAT(TEXT("FastLink Time"), STAT_VulkanGPLFastLinkTime, STATGROUP_VulkanGraphicPipelineLibs);
DECLARE_CYCLE_STAT(TEXT("Optimized Time"), STAT_VulkanGPLOptimizedTime, STATGROUP_VulkanGraphicPipelineLibs);

const TCHAR* LexToString(EVulkanPipelineCacheType CacheType)
{
	static const TCHAR* CacheTypeNames[] =
	{
	//	TEXT("VertexInput"),
		TEXT("PreRasterShaders"),
		TEXT("FragmentShader"),
	//	TEXT("FragmentOutput"),
		TEXT("OptimizedPipeline"),
		TEXT("ComputePipeline")
	};
	static_assert(UE_ARRAY_COUNT(CacheTypeNames) == (int32)EVulkanPipelineCacheType::Count, "Cache name table out of sync with EVulkanPipelineCacheType!");

	check(CacheType < EVulkanPipelineCacheType::Count);
	return CacheTypeNames[(int32)CacheType];
}

static const TCHAR* LexToString(EVulkanPipelineCacheMethod CacheMethod)
{
	switch (CacheMethod)
	{
	case EVulkanPipelineCacheMethod::PipelineCache:
		return TEXT("PipelineCache");
	case EVulkanPipelineCacheMethod::PipelineBinary:
		return TEXT("PipelineBinary");
	default:
		return TEXT("None");
	}
}

EVulkanPipelineCacheMethod GetVulkanRequestedPipelineCacheMethod()
{
	if (GVulkanGraphicPipelineLibraryCacheMode == (int32)EVulkanPipelineCacheMode::Disabled)
	{
		return EVulkanPipelineCacheMethod::None;
	}

	switch (GVulkanGraphicPipelineLibraryCachePreference)
	{
	case (int32)EVulkanPipelineCacheMethod::PipelineCache:
		return EVulkanPipelineCacheMethod::PipelineCache;
	case (int32)EVulkanPipelineCacheMethod::PipelineBinary:
		return EVulkanPipelineCacheMethod::PipelineBinary;
	default:
		return EVulkanPipelineCacheMethod::None;
	}
}

bool IsVulkanPipelineCacheTypeInMode(EVulkanPipelineCacheType CacheType, int32 CacheMode)
{
	switch (CacheType)
	{
	case EVulkanPipelineCacheType::PreRasterShaders:
	case EVulkanPipelineCacheType::FragmentShader:
		// Cache shader libraries in mode 1=All or 2=LibrariesOnly
		return (CacheMode == (int32)EVulkanPipelineCacheMode::CacheAll) || (CacheMode == (int32)EVulkanPipelineCacheMode::ShaderLibrariesOnly);
	case EVulkanPipelineCacheType::OptimizedPipeline:
		// Cache complete pipelines in mode 1=All or 3=OptimizedOnly
		return (CacheMode == (int32)EVulkanPipelineCacheMode::CacheAll) || (CacheMode == (int32)EVulkanPipelineCacheMode::OptimizedPipelinesOnly);
	case EVulkanPipelineCacheType::ComputePipeline:
		// Cache compute when individual shaders or full pipelines are cached
		return (CacheMode == (int32)EVulkanPipelineCacheMode::CacheAll) ||
			(CacheMode == (int32)EVulkanPipelineCacheMode::ShaderLibrariesOnly) ||
			(CacheMode == (int32)EVulkanPipelineCacheMode::OptimizedPipelinesOnly);
	default:
		checkNoEntry();
		return false;
	}
}

FVulkanGraphicsPipelineLibraryManager::FVulkanGraphicsPipelineLibraryManager(FVulkanDevice& InDevice)
	: Device(InDevice)
	, PipelineBinaryCacheManager(MakeUnique<FVulkanPipelineBinaryCacheManager>(InDevice))
	, PipelineCacheManager(MakeUnique<FVulkanPipelineCacheManager>(InDevice))
{
}

FVulkanGraphicsPipelineLibraryManager::~FVulkanGraphicsPipelineLibraryManager()
{
	if (LastOptimizedPipelineTask.IsValid() && !LastOptimizedPipelineTask->IsComplete())
	{
		LastOptimizedPipelineTask->Wait();
	}

	for (VkPipeline& VertexInputPipelineLibraryVS : VertexInputPipelineLibrariesVS)
	{
		if (VertexInputPipelineLibraryVS)
		{
			VulkanRHI::vkDestroyPipeline(Device.GetHandle(), VertexInputPipelineLibraryVS, VULKAN_CPU_ALLOCATOR);
			VertexInputPipelineLibraryVS = VK_NULL_HANDLE;
		}
	}
	if (VertexInputPipelineLibraryMS)
	{
		VulkanRHI::vkDestroyPipeline(Device.GetHandle(), VertexInputPipelineLibraryMS, VULKAN_CPU_ALLOCATOR);
		VertexInputPipelineLibraryMS = VK_NULL_HANDLE;
	}
	if (EmptyFragmentStageLibrary)
	{
		VulkanRHI::vkDestroyPipeline(Device.GetHandle(), EmptyFragmentStageLibrary, VULKAN_CPU_ALLOCATOR);
		EmptyFragmentStageLibrary = VK_NULL_HANDLE;
	}
	for (auto& Pair : FragmentOutputStatePipelineLibraries)
	{
		VulkanRHI::vkDestroyPipeline(Device.GetHandle(), Pair.Value, VULKAN_CPU_ALLOCATOR);
	}
	FragmentOutputStatePipelineLibraries.Empty();
}

void FVulkanGraphicsPipelineLibraryManager::InitAndLoad()
{
	if (Device.GetOptionalExtensionProperties().GraphicsPipelineLibraryProperties.graphicsPipelineLibraryFastLinking)
	{
		GraphicPipelineLibraryLinkingMode = GVulkanGraphicPipelineLibraryLinkingModeCvar.GetValueOnAnyThread();
	}
	else
	{
		// If fast linking is not supported, then all pipelines all fully optimized when first created
		GraphicPipelineLibraryLinkingMode = 1;
	}

	if (!Device.SupportsGraphicPipelineLibraries())
	{
		return;
	}

	CreateVertexInputLibraries();
	CreateEmptyFragmentStageLibrary();

	// Only the manager of the selected caching method is initialized, the other one stays disabled
	EVulkanPipelineCacheMethod CacheMethod = GetVulkanRequestedPipelineCacheMethod();
	if (CacheMethod == EVulkanPipelineCacheMethod::PipelineBinary)
	{
		PipelineBinaryCacheManager->InitAndLoad(GVulkanGraphicPipelineLibraryCacheMode);
		if (!PipelineBinaryCacheManager->IsEnabled())
		{
			UE_LOGF(LogVulkanRHI, Display, "FVulkanGraphicsPipelineLibraryManager: pipeline binaries can't be used on this device, pipelines are cached in VkPipelineCache objects instead.");
			CacheMethod = EVulkanPipelineCacheMethod::PipelineCache;
		}
	}
	if (CacheMethod == EVulkanPipelineCacheMethod::PipelineCache)
	{
		PipelineCacheManager->InitAndLoad(GVulkanGraphicPipelineLibraryCacheMode);
	}

	TStringBuilder<256> CachedTypes;
	for (int32 CacheTypeIndex = 0; CacheTypeIndex < (int32)EVulkanPipelineCacheType::Count; ++CacheTypeIndex)
	{
		const EVulkanPipelineCacheType CacheType = (EVulkanPipelineCacheType)CacheTypeIndex;
		if (PipelineBinaryCacheManager->IsCacheTypeEnabled(CacheType) || PipelineCacheManager->IsCacheTypeEnabled(CacheType))
		{
			CachedTypes.Appendf(TEXT(" %s"), LexToString(CacheType));
		}
	}
	UE_LOGF(LogVulkanRHI, Display, "FVulkanGraphicsPipelineLibraryManager: caching method is %ls, cached types of pipelines:%ls",
		LexToString(CacheMethod), (CachedTypes.Len() > 0) ? *CachedTypes : TEXT(" none"));
}

void FVulkanGraphicsPipelineLibraryManager::Tick()
{
	PipelineBinaryCacheManager->Tick();
	PipelineCacheManager->Tick();
}

void FVulkanGraphicsPipelineLibraryManager::Save()
{
	PipelineBinaryCacheManager->Save();
	PipelineCacheManager->Save();
}

extern bool GEnableGfxPipelineCrashContext;
VkPipeline FVulkanGraphicsPipelineLibraryManager::WrappedCreatePipeline(VkGraphicsPipelineCreateInfo& CreateInfo, VkPipelineCache PipelineCacheHandle, TArrayView<FVulkanShader*> Shaders)
{
#if WITH_ADDITIONAL_CRASH_CONTEXTS
	// during a crash write out the shader hashes and give the platform's pipeline crash handler an opportunity.
	const uint32 ThreadId = FPlatformTLS::GetCurrentThreadId();
	auto AddToCrash = [Shaders, ThreadId](FCrashContextExtendedWriter& Writer)
	{
		TCHAR ExtraString[64] = { 0 };
		FCString::Snprintf(ExtraString, UE_ARRAY_COUNT(ExtraString), TEXT("(tid:%u)"), ThreadId);
		FVulkanPlatform::OnCreatePipelineCrash(Writer, Shaders, ThreadId, ExtraString, false);
	};

	UE_ADD_CRASH_CONTEXT_SCOPE((GEnableGfxPipelineCrashContext ? MoveTemp(AddToCrash) : TUniqueFunction<void(FCrashContextExtendedWriter&)>([](FCrashContextExtendedWriter&) {})));
#endif

	VkPipeline OutPipeline = VK_NULL_HANDLE;
	VERIFYVULKANRESULT(VulkanRHI::vkCreateGraphicsPipelines(Device.GetHandle(), PipelineCacheHandle, 1, &CreateInfo, VULKAN_CPU_ALLOCATOR, &OutPipeline));
	return OutPipeline;
}

extern bool GEnableComputePipelineCrashContext;
VkPipeline FVulkanGraphicsPipelineLibraryManager::WrappedCreatePipeline(VkComputePipelineCreateInfo& CreateInfo, VkPipelineCache PipelineCacheHandle, TArrayView<FVulkanShader*> Shaders)
{
#if WITH_ADDITIONAL_CRASH_CONTEXTS
	// during a crash write out the shader hashes and give the platform's pipeline crash handler an opportunity.
	const uint32 ThreadId = FPlatformTLS::GetCurrentThreadId();
	auto AddToCrash = [Shaders, ThreadId](FCrashContextExtendedWriter& Writer)
	{
		TCHAR ExtraString[64] = { 0 };
		FCString::Snprintf(ExtraString, UE_ARRAY_COUNT(ExtraString), TEXT("(tid:%u)"), ThreadId);
		FVulkanPlatform::OnCreatePipelineCrash(Writer, Shaders, ThreadId, ExtraString, false);
	};

	UE_ADD_CRASH_CONTEXT_SCOPE((GEnableComputePipelineCrashContext ? MoveTemp(AddToCrash) : TUniqueFunction<void(FCrashContextExtendedWriter&)>([](FCrashContextExtendedWriter&) {})));
#endif

	VkPipeline OutPipeline = VK_NULL_HANDLE;
	VERIFYVULKANRESULT(VulkanRHI::vkCreateComputePipelines(Device.GetHandle(), PipelineCacheHandle, 1, &CreateInfo, VULKAN_CPU_ALLOCATOR, &OutPipeline));
	return OutPipeline;
}

template <typename TPipelineCreateInfo>
VkPipeline FVulkanGraphicsPipelineLibraryManager::CreatePipelineWithPipelineCache(EVulkanPipelineCacheType CacheType, TPipelineCreateInfo& CreateInfo, TArrayView<FVulkanShader*> ShaderRefs)
{
	const VkPipelineCache PipelineCacheHandle = PipelineCacheManager->GetPipelineCache(CacheType);
	const VkPipeline Pipeline = WrappedCreatePipeline(CreateInfo, PipelineCacheHandle, ShaderRefs);
	if (PipelineCacheHandle != VK_NULL_HANDLE)
	{
		PipelineCacheManager->OnPipelineCreated(CacheType);
	}
	return Pipeline;
}

template <typename TPipelineCreateInfo>
VkPipeline FVulkanGraphicsPipelineLibraryManager::CreateAndCapturePipeline(EVulkanPipelineCacheType CacheType, const FVulkanPipelineBinaryKey& PipelineKey, TPipelineCreateInfo& CreateInfo, VkPipelineCreateFlags2CreateInfo& Flags2CreateInfo, TArrayView<FVulkanShader*> ShaderRefs)
{
	// The flags struct only lives for this creation, safe to modify in place.
	Flags2CreateInfo.flags |= VK_PIPELINE_CREATE_2_CAPTURE_DATA_BIT_KHR;

	// A pipeline that captures its data can't be created with a VkPipelineCache
	const VkPipeline Pipeline = WrappedCreatePipeline(CreateInfo, VK_NULL_HANDLE, ShaderRefs);
	PipelineBinaryCacheManager->CapturePipelineBinaries(CacheType, PipelineKey, Pipeline);
	return Pipeline;
}

template <typename TPipelineCreateInfo>
VkPipeline FVulkanGraphicsPipelineLibraryManager::FindOrCreatePipeline(EVulkanPipelineCacheType CacheType, TPipelineCreateInfo& CreateInfo, VkPipelineCreateFlags2CreateInfo& Flags2CreateInfo, TArrayView<FVulkanShader*> ShaderRefs)
{
	if (!PipelineBinaryCacheManager->IsCacheTypeEnabled(CacheType))
	{
		return CreatePipelineWithPipelineCache(CacheType, CreateInfo, ShaderRefs);
	}

	// Key the lookup on the pristine create info, before any capture or binary structs are chained in.
	FVulkanPipelineBinaryKey PipelineKey;
	if (!PipelineBinaryCacheManager->GetPipelineKey(CreateInfo, PipelineKey))
	{
		return WrappedCreatePipeline(CreateInfo, VK_NULL_HANDLE, ShaderRefs);
	}

	const VkPipeline Pipeline = PipelineBinaryCacheManager->FindPipeline(CacheType, CreateInfo, PipelineKey);
	if (Pipeline != VK_NULL_HANDLE)
	{
		return Pipeline;
	}

	return CreateAndCapturePipeline(CacheType, PipelineKey, CreateInfo, Flags2CreateInfo, ShaderRefs);
}


struct FLinkedGraphicsPipelineCreateInfo
{
	TArray<VkPipeline, TInlineAllocator<ShaderStage::NumGraphicsStages>> Libraries;
	VkPipelineLibraryCreateInfoKHR LibraryCreateInfo;
	VkPipelineCreateFlags2CreateInfo Flags2CreateInfo;
	VkGraphicsPipelineCreateInfo LinkedPipelineCreateInfo;

	FLinkedGraphicsPipelineCreateInfo(FVulkanDevice& Device, FVulkanGraphicsPipelineState& GraphicsPipelineState)
	{
		FVulkanGraphicsPipelineLibraryManager* Mgr = Device.GetGraphicsPipelineLibraryManager();

		if (VkPipeline MeshLibrary = GraphicsPipelineState.GetPipelineLibrary(ShaderStage::Mesh))
		{
			Libraries.Add(Mgr->VertexInputPipelineLibraryMS);
			Libraries.Add(MeshLibrary);
		}
		else if (VkPipeline VertexLibrary = GraphicsPipelineState.GetPipelineLibrary(ShaderStage::Vertex))
		{
			Libraries.Add(Mgr->GetVertexInputLibraryVS((VkPrimitiveTopology)GraphicsPipelineState.Desc.Topology));
			Libraries.Add(VertexLibrary);
		}

		if (VkPipeline PixelLibrary = GraphicsPipelineState.GetPipelineLibrary(ShaderStage::Pixel))
		{
			Libraries.Add(PixelLibrary);
		}
		else
		{
			Libraries.Add(Mgr->EmptyFragmentStageLibrary);
		}

		Libraries.Add(Mgr->FindOrCreateFragmentOutputStateLibrary(GraphicsPipelineState));

		LibraryCreateInfo = {
			.sType = VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR,
			.pNext = nullptr,
			.libraryCount = (uint32)Libraries.Num(),
			.pLibraries = Libraries.GetData()
		};

		// The flags struct is local so we can query and alter it
		Flags2CreateInfo = {
			.sType = VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO,
			.pNext = &LibraryCreateInfo,
			.flags = Device.GetBindlessDescriptorManager()->GetPipelineCreateFlag()
		};

		ZeroVulkanStruct(LinkedPipelineCreateInfo, VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
		LinkedPipelineCreateInfo.pNext = &Flags2CreateInfo;
		LinkedPipelineCreateInfo.flags = 0;  // using VkPipelineCreateFlags2CreateInfo
		LinkedPipelineCreateInfo.layout = Device.GetBindlessDescriptorManager()->GetPipelineLayout();
	}
};

VkPipeline FVulkanGraphicsPipelineLibraryManager::LinkGraphicsPipeline(FVulkanGraphicsPipelineState& GraphicsPipelineState)
{
	FLinkedGraphicsPipelineCreateInfo CreateInfo(Device, GraphicsPipelineState);
	TStaticArray<FVulkanShader*, ShaderStage::NumGraphicsStages> ShaderArray = GraphicsPipelineState.GetShaderArray();

	// Stays empty unless the optimized pipeline is stored in the pipeline binary cache
	FVulkanPipelineBinaryKey PipelineKey;

	if (GraphicPipelineLibraryLinkingMode != 0)
	{
		// Add the optimized flag for the lookup in the cache
		CreateInfo.Flags2CreateInfo.flags |= VK_PIPELINE_CREATE_2_LINK_TIME_OPTIMIZATION_BIT_EXT;

		VkPipeline OptimizedPipeline = VK_NULL_HANDLE;
		bool bCreateOptimizedPipelineNow = (GraphicPipelineLibraryLinkingMode == 1);

		// Look for the fully optimized pipeline first
		if (PipelineBinaryCacheManager->IsCacheTypeEnabled(EVulkanPipelineCacheType::OptimizedPipeline))
		{
			// Key the lookup on the pristine create info, before any capture or binary structs are chained in.
			if (PipelineBinaryCacheManager->GetPipelineKey(CreateInfo.LinkedPipelineCreateInfo, PipelineKey))
			{
				OptimizedPipeline = PipelineBinaryCacheManager->FindPipeline(EVulkanPipelineCacheType::OptimizedPipeline, CreateInfo.LinkedPipelineCreateInfo, PipelineKey);
			}
			else
			{
				// The driver gave no key to store the optimized pipeline under, create it right away without the cache
				bCreateOptimizedPipelineNow = true;
			}
		}
		else if (!bCreateOptimizedPipelineNow)
		{
			OptimizedPipeline = FindOptimizedPipelineInPipelineCache(CreateInfo);
		}

		if ((OptimizedPipeline == VK_NULL_HANDLE) && bCreateOptimizedPipelineNow)
		{
			SCOPE_CYCLE_COUNTER(STAT_VulkanGPLOptimizedTime);
			if (PipelineKey.KeySize > 0)
			{
				OptimizedPipeline = CreateAndCapturePipeline(EVulkanPipelineCacheType::OptimizedPipeline, PipelineKey, CreateInfo.LinkedPipelineCreateInfo, CreateInfo.Flags2CreateInfo, ShaderArray);
			}
			else
			{
				OptimizedPipeline = CreatePipelineWithPipelineCache(EVulkanPipelineCacheType::OptimizedPipeline, CreateInfo.LinkedPipelineCreateInfo, ShaderArray);
			}
		}

		if (OptimizedPipeline != VK_NULL_HANDLE)
		{
			INC_DWORD_STAT(STAT_VulkanNumPSOs);
			return OptimizedPipeline;
		}

		CreateInfo.Flags2CreateInfo.flags &= ~VK_PIPELINE_CREATE_2_LINK_TIME_OPTIMIZATION_BIT_EXT;
	}

	// Create the fast linked pipeline that will be returned and used right away. It costs the driver
	// next to nothing to create, so it is not stored in any cache.
	VkPipeline Pipeline = VK_NULL_HANDLE;
	{
		SCOPE_CYCLE_COUNTER(STAT_VulkanGPLFastLinkTime);
		Pipeline = WrappedCreatePipeline(CreateInfo.LinkedPipelineCreateInfo, VK_NULL_HANDLE, ShaderArray);
	}
	INC_DWORD_STAT(STAT_VulkanNumPSOs);

	if (GraphicPipelineLibraryLinkingMode == 2)
	{
		DispatchReplacementTask(GraphicsPipelineState, Pipeline, PipelineKey);
	}

	return Pipeline;
}

VkPipeline FVulkanGraphicsPipelineLibraryManager::FindOptimizedPipelineInPipelineCache(FLinkedGraphicsPipelineCreateInfo& CreateInfo)
{
	const VkPipelineCache PipelineCacheHandle = PipelineCacheManager->GetPipelineCache(EVulkanPipelineCacheType::OptimizedPipeline);

	// Without cache control the lookup is left to the replacement task, which creates the optimized pipeline with the same VkPipelineCache
	if ((PipelineCacheHandle == VK_NULL_HANDLE) || !Device.GetOptionalExtensions().HasEXTPipelineCreationCacheControl)
	{
		return VK_NULL_HANDLE;
	}

	CreateInfo.Flags2CreateInfo.flags |= VK_PIPELINE_CREATE_2_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
	VkPipeline Pipeline = VK_NULL_HANDLE;
	const VkResult Result = VulkanRHI::vkCreateGraphicsPipelines(Device.GetHandle(), PipelineCacheHandle, 1, &CreateInfo.LinkedPipelineCreateInfo, VULKAN_CPU_ALLOCATOR, &Pipeline);
	CreateInfo.Flags2CreateInfo.flags &= ~VK_PIPELINE_CREATE_2_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;

	// VK_PIPELINE_COMPILE_REQUIRED is the expected miss. Errors are left for the regular creation of the pipeline to report.
	return (Result == VK_SUCCESS) ? Pipeline : VK_NULL_HANDLE;
}

void FVulkanGraphicsPipelineLibraryManager::DispatchReplacementTask(FVulkanGraphicsPipelineState& GraphicsPipelineState, const VkPipeline FastLinkedPipeline, const FVulkanPipelineBinaryKey& PipelineKey)
{
	// Keep resources alive for the duration of the async task
	TRefCountPtr<FVulkanGraphicsPipelineState> PipelineStateRef = &GraphicsPipelineState;

	// Optimized pipeline compiles run on background priority threads one at a time
	FScopeLock Lock(&PipelineTaskCS);
	FGraphEventArray Prerequisites;
	if (LastOptimizedPipelineTask.IsValid())
	{
		Prerequisites.Add(LastOptimizedPipelineTask);
	}
	FGraphEventRef NewTask = FFunctionGraphTask::CreateAndDispatchWhenReady(
		[PipelineKey, FastLinkedPipeline, PipelineStateRef = MoveTemp(PipelineStateRef), this]()
		{
			SCOPE_CYCLE_COUNTER(STAT_VulkanGPLOptimizedTime);

			FLinkedGraphicsPipelineCreateInfo AsyncCreateInfo(Device, *PipelineStateRef);
			AsyncCreateInfo.Flags2CreateInfo.flags |= VK_PIPELINE_CREATE_2_LINK_TIME_OPTIMIZATION_BIT_EXT;

			VkPipeline OptimizedPipeline;
			if (PipelineKey.KeySize > 0)
			{
				OptimizedPipeline = CreateAndCapturePipeline(EVulkanPipelineCacheType::OptimizedPipeline, PipelineKey, AsyncCreateInfo.LinkedPipelineCreateInfo, AsyncCreateInfo.Flags2CreateInfo, PipelineStateRef->GetShaderArray());
			}
			else
			{
				OptimizedPipeline = CreatePipelineWithPipelineCache(EVulkanPipelineCacheType::OptimizedPipeline, AsyncCreateInfo.LinkedPipelineCreateInfo, PipelineStateRef->GetShaderArray());
			}

			if (OptimizedPipeline != VK_NULL_HANDLE)
			{
				PipelineStateRef.GetReference()->SetOptimizedPipeline(FastLinkedPipeline, OptimizedPipeline);
			}

		}, TStatId(), &Prerequisites, ENamedThreads::AnyBackgroundThreadNormalTask);

	LastOptimizedPipelineTask = NewTask;
}



template <typename ReturnType>
static const ReturnType* FindPNext(VkStructureType SearchType, const void* pNext)
{
	while (pNext && ((const VkBaseInStructure*)pNext)->sType != SearchType)
	{
		pNext = ((const VkBaseInStructure*)pNext)->pNext;
	}

	return (const ReturnType*)pNext;
}

VkPipeline FVulkanGraphicsPipelineLibraryManager::CreateGraphicsPipelineLibrary(EVulkanPipelineCacheType CacheType, const VkGraphicsPipelineCreateInfo& InCreateInfo, FVulkanShader* Shader)
{
	checkfSlow(!FindPNext<VkPipelineCreateFlags2CreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO, InCreateInfo.pNext),
		TEXT("VkPipelineCreateFlags2CreateInfo should not be added to pNext chain libraries are created with a standard set of flags."));

	// Create a copy we will alter to add the Flags2
	VkGraphicsPipelineCreateInfo CreateInfo = InCreateInfo;

	// The flags struct is local so we can query and alter it
	VkPipelineCreateFlags2CreateInfo Flags2CreateInfo = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO,
		.pNext = nullptr,
		.flags = VK_PIPELINE_CREATE_2_LIBRARY_BIT_KHR | Device.GetBindlessDescriptorManager()->GetPipelineCreateFlag() |
				 VK_PIPELINE_CREATE_2_RETAIN_LINK_TIME_OPTIMIZATION_INFO_BIT_EXT // always keep it so that the cache can still be used if opt is turned on later
	};
	AddToPNext(CreateInfo, Flags2CreateInfo);

	const VkPipeline Pipeline = FindOrCreatePipeline(CacheType, CreateInfo, Flags2CreateInfo, MakeArrayView(&Shader, 1));
	INC_DWORD_STAT(STAT_VulkanNumPSOs);
	return Pipeline;
}


void FVulkanGraphicsPipelineLibraryManager::CreateVertexInputLibraries()
{
	INC_DWORD_STAT(STAT_VulkanNumVertexInputLibs);
#if VULKAN_ENABLE_AGGRESSIVE_STATS
	TRACE_CPUPROFILER_EVENT_SCOPE(VulkanVertexInputLibTime);
#endif

	// Set default values for unused states
	VkPipelineVertexInputStateCreateInfo VertexInputStateCreateInfo;
	ZeroVulkanStruct(VertexInputStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
	VkPipelineInputAssemblyStateCreateInfo InputAssemblyStateCreateInfo;
	ZeroVulkanStruct(InputAssemblyStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);

	// See table for vertex input: https://docs.vulkan.org/guide/latest/dynamic_state_map.html
	const VkDynamicState VertexInputDynamicStates[] = {
		VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY,
		VK_DYNAMIC_STATE_VERTEX_INPUT_EXT
	};

	VkPipelineDynamicStateCreateInfo DynamicStateCreateInfo;
	ZeroVulkanStruct(DynamicStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
	DynamicStateCreateInfo.dynamicStateCount = UE_ARRAY_COUNT(VertexInputDynamicStates);
	DynamicStateCreateInfo.pDynamicStates = VertexInputDynamicStates;

	const VkPipelineCreateFlags2CreateInfo Flags2CreateInfo = {
	.sType = VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO,
	.pNext = nullptr,
	.flags = VK_PIPELINE_CREATE_2_LIBRARY_BIT_KHR |
		Device.GetBindlessDescriptorManager()->GetPipelineCreateFlag() |
		VK_PIPELINE_CREATE_2_RETAIN_LINK_TIME_OPTIMIZATION_INFO_BIT_EXT
	};

	const VkGraphicsPipelineLibraryCreateInfoEXT LibraryInfo = {
		.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
		.pNext = &Flags2CreateInfo,
		.flags = VK_GRAPHICS_PIPELINE_LIBRARY_VERTEX_INPUT_INTERFACE_BIT_EXT
	};

	VkGraphicsPipelineCreateInfo GraphicsPipelineCreateInfo;
	ZeroVulkanStruct(GraphicsPipelineCreateInfo, VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
	GraphicsPipelineCreateInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	GraphicsPipelineCreateInfo.pNext = &LibraryInfo;
	GraphicsPipelineCreateInfo.flags = 0; // using VkPipelineCreateFlags2CreateInfo
	GraphicsPipelineCreateInfo.layout = Device.GetBindlessDescriptorManager()->GetPipelineLayout();
	GraphicsPipelineCreateInfo.pVertexInputState = &VertexInputStateCreateInfo;
	GraphicsPipelineCreateInfo.pInputAssemblyState = &InputAssemblyStateCreateInfo;
	GraphicsPipelineCreateInfo.pDynamicState = &DynamicStateCreateInfo;

	// The topology each class is created with, in the order of ETopologyClass. Any topology of the class can then be set dynamically.
	static const VkPrimitiveTopology ClassTopologies[] = {
		VK_PRIMITIVE_TOPOLOGY_POINT_LIST,
		VK_PRIMITIVE_TOPOLOGY_LINE_LIST,
		VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST
	};
	static_assert(UE_ARRAY_COUNT(ClassTopologies) == (int32)ETopologyClass::Count, "Topology table out of sync with ETopologyClass!");

	for (int32 ClassIndex = 0; ClassIndex < (int32)ETopologyClass::Count; ++ClassIndex)
	{
		InputAssemblyStateCreateInfo.topology = ClassTopologies[ClassIndex];
		VERIFYVULKANRESULT(VulkanRHI::vkCreateGraphicsPipelines(Device.GetHandle(), VK_NULL_HANDLE, 1, &GraphicsPipelineCreateInfo, VULKAN_CPU_ALLOCATOR, &VertexInputPipelineLibrariesVS[ClassIndex]));
		INC_DWORD_STAT(STAT_VulkanNumPSOs);
	}

	if (Device.GetOptionalExtensions().HasEXTMeshShader)
	{
		// Mesh shader is the same, but without the dynamic states (no topology, no vertex input)
		DynamicStateCreateInfo.dynamicStateCount = 0;
		DynamicStateCreateInfo.pDynamicStates = nullptr;

		VERIFYVULKANRESULT(VulkanRHI::vkCreateGraphicsPipelines(Device.GetHandle(), VK_NULL_HANDLE, 1, &GraphicsPipelineCreateInfo, VULKAN_CPU_ALLOCATOR, &VertexInputPipelineLibraryMS));
		INC_DWORD_STAT(STAT_VulkanNumPSOs);
	}
}

VkPipeline FVulkanGraphicsPipelineLibraryManager::GetVertexInputLibraryVS(VkPrimitiveTopology Topology) const
{
	switch (Topology)
	{
	case VK_PRIMITIVE_TOPOLOGY_POINT_LIST:
		return VertexInputPipelineLibrariesVS[(int32)ETopologyClass::Point];
	case VK_PRIMITIVE_TOPOLOGY_LINE_LIST:
	case VK_PRIMITIVE_TOPOLOGY_LINE_STRIP:
		return VertexInputPipelineLibrariesVS[(int32)ETopologyClass::Line];
	case VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST:
	case VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP:
	case VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN:
		return VertexInputPipelineLibrariesVS[(int32)ETopologyClass::Triangle];
	default:
		checkf(false, TEXT("Primitive topology %d has no vertex input library."), (int32)Topology);
		return VK_NULL_HANDLE;
	}
}

void FVulkanGraphicsPipelineLibraryManager::CreateEmptyFragmentStageLibrary()
{
	INC_DWORD_STAT(STAT_VulkanNumPSLibs);
#if VULKAN_ENABLE_AGGRESSIVE_STATS
	TRACE_CPUPROFILER_EVENT_SCOPE(VulkanPSLibTime);
#endif

	const VkRenderingInputAttachmentIndexInfo InputAttachmentIndexInfo = GetDefaultRenderingInputAttachmentIndexInfo((uint32)FVulkanShaderHeader::EAttachmentType::Count);

	VkPipelineRenderingCreateInfo RenderingCreateInfo;
	ZeroVulkanStruct(RenderingCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
	RenderingCreateInfo.viewMask = 0;  // :todo-jn: fill viewMask for multiview
	RenderingCreateInfo.pNext = &InputAttachmentIndexInfo;

	// See table for fragment shader: https://docs.vulkan.org/guide/latest/dynamic_state_map.html
	const VkDynamicState FragmentShaderDynamicStates[] = {
		VK_DYNAMIC_STATE_STENCIL_REFERENCE,
		VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
		VK_DYNAMIC_STATE_STENCIL_WRITE_MASK,
		VK_DYNAMIC_STATE_DEPTH_BOUNDS,
		VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE, // ext1
		VK_DYNAMIC_STATE_STENCIL_OP, // ext1
		VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, // ext1
		VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE, // ext1
		VK_DYNAMIC_STATE_DEPTH_BOUNDS_TEST_ENABLE, // ext1
		VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, // ext1
		VK_DYNAMIC_STATE_RASTERIZATION_SAMPLES_EXT, // ext3
		VK_DYNAMIC_STATE_ALPHA_TO_COVERAGE_ENABLE_EXT // ext3
	};

	VkPipelineDynamicStateCreateInfo DynamicStateCreateInfo;
	ZeroVulkanStruct(DynamicStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
	DynamicStateCreateInfo.dynamicStateCount = UE_ARRAY_COUNT(FragmentShaderDynamicStates);
	DynamicStateCreateInfo.pDynamicStates = FragmentShaderDynamicStates;

	// These struct's important fields are dynamic, set the rest to the default
	VkPipelineMultisampleStateCreateInfo MultisampleStateCreateInfo;
	ZeroVulkanStruct(MultisampleStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
	VkPipelineDepthStencilStateCreateInfo DepthStencilStateCreateInfo;
	ZeroVulkanStruct(DepthStencilStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);

	const VkGraphicsPipelineLibraryCreateInfoEXT LibraryInfo = {
		.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
		.pNext = &RenderingCreateInfo,
		.flags = VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT
	};

	const VkPipelineCreateFlags2CreateInfo Flags2CreateInfo = {
	.sType = VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO,
	.pNext = &LibraryInfo,
	.flags = VK_PIPELINE_CREATE_2_LIBRARY_BIT_KHR |
		Device.GetBindlessDescriptorManager()->GetPipelineCreateFlag() |
		VK_PIPELINE_CREATE_2_RETAIN_LINK_TIME_OPTIMIZATION_INFO_BIT_EXT
	};

	VkGraphicsPipelineCreateInfo GraphicsPipelineCreateInfo;
	ZeroVulkanStruct(GraphicsPipelineCreateInfo, VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
	GraphicsPipelineCreateInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	GraphicsPipelineCreateInfo.pNext = &Flags2CreateInfo;
	GraphicsPipelineCreateInfo.flags = 0; // using VkPipelineCreateFlags2CreateInfo
	GraphicsPipelineCreateInfo.pMultisampleState = &MultisampleStateCreateInfo;
	GraphicsPipelineCreateInfo.pDepthStencilState = &DepthStencilStateCreateInfo;
	GraphicsPipelineCreateInfo.layout = Device.GetBindlessDescriptorManager()->GetPipelineLayout();
	GraphicsPipelineCreateInfo.pDynamicState = &DynamicStateCreateInfo;

	if (FVulkanPlatform::SupportsNullPixelShader())
	{
		VERIFYVULKANRESULT(VulkanRHI::vkCreateGraphicsPipelines(Device.GetHandle(), VK_NULL_HANDLE, 1, &GraphicsPipelineCreateInfo, VULKAN_CPU_ALLOCATOR, &EmptyFragmentStageLibrary));
	}
	else
	{
		// Add the NullPS for platforms that don't allow a null pixel stage
		FVulkanPixelShader* PixelShader = ResourceCast(TShaderMapRef<FNULLPS>(GetGlobalShaderMap(GMaxRHIShaderPlatform)).GetPixelShader());

		// Owns the decompressed code when the SPIR-V is stored compressed, it must stay alive until the pipeline is created
		FVulkanShader::FSpirvCode SpirvCode = PixelShader->GetSpirvCode();
		const VkShaderModuleCreateInfo ModuleCreateInfo = {
			.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
			.pNext = nullptr,
			.flags = 0,
			.codeSize = (size_t)SpirvCode.GetCodeSizeInBytes(),
			.pCode = SpirvCode.GetCodeView().GetData()
		};

		ANSICHAR EntryPoint[24];
		PixelShader->GetEntryPoint(EntryPoint, 24);
		VkPipelineShaderStageCreateInfo ShaderStageCreateInfo = {
			.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
			.pNext = &ModuleCreateInfo,
			.flags = 0,
			.stage = VK_SHADER_STAGE_FRAGMENT_BIT,
			.module = VK_NULL_HANDLE,  // specified in pNext chain
			.pName = EntryPoint,
			.pSpecializationInfo = nullptr
		};

		GraphicsPipelineCreateInfo.stageCount = 1;
		GraphicsPipelineCreateInfo.pStages = &ShaderStageCreateInfo;

		VkShaderDescriptorSetAndBindingMappingInfoEXT BindingMappingInfo;
		if (Device.GetBindlessDescriptorManager()->UseDescriptorHeaps())
		{
			TConstArrayView<VkDescriptorSetAndBindingMappingEXT> BindingMappings = Device.GetBindlessDescriptorManager()->GetBindingMappings(SF_Pixel, false);
			BindingMappingInfo = {
				.sType = VK_STRUCTURE_TYPE_SHADER_DESCRIPTOR_SET_AND_BINDING_MAPPING_INFO_EXT,
				.pNext = nullptr,
				.mappingCount = (uint32)BindingMappings.Num(),
				.pMappings = BindingMappings.GetData()
			};

			AddToPNext(ShaderStageCreateInfo, BindingMappingInfo);
		}

		VERIFYVULKANRESULT(VulkanRHI::vkCreateGraphicsPipelines(Device.GetHandle(), VK_NULL_HANDLE, 1, &GraphicsPipelineCreateInfo, VULKAN_CPU_ALLOCATOR, &EmptyFragmentStageLibrary));
	}

	INC_DWORD_STAT(STAT_VulkanNumPSOs);
}

VkPipeline FVulkanGraphicsPipelineLibraryManager::FindOrCreateFragmentOutputStateLibrary(const FVulkanGraphicsPipelineState& GraphicsPipelineState)
{
	TStaticArray<VkFormat, MaxSimultaneousRenderTargets> ColorAttachmentFormats;
	VkPipelineRenderingCreateInfo PipelineRenderingCreateInfo;
	ZeroVulkanStruct(PipelineRenderingCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
	FVulkanPipelineStateCacheManager::FillDynamicRenderingCreateInfo(GraphicsPipelineState.Desc.RenderTargets, PipelineRenderingCreateInfo, ColorAttachmentFormats);

	uint32 LibraryCRC = FCrc::MemCrc32(PipelineRenderingCreateInfo.pColorAttachmentFormats, PipelineRenderingCreateInfo.colorAttachmentCount * sizeof(VkFormat));
	LibraryCRC = FCrc::MemCrc32(&PipelineRenderingCreateInfo.depthAttachmentFormat, sizeof(VkFormat), LibraryCRC);
	LibraryCRC = FCrc::MemCrc32(&PipelineRenderingCreateInfo.stencilAttachmentFormat, sizeof(VkFormat), LibraryCRC);

	FScopeLock Lock(&FragmentOutputStateCS);
	if (VkPipeline* ExistingPipelineLibrary = FragmentOutputStatePipelineLibraries.Find(LibraryCRC))
	{
		return *ExistingPipelineLibrary;
	}

	INC_DWORD_STAT(STAT_VulkanNumFragOutputStateLibs);
#if VULKAN_ENABLE_AGGRESSIVE_STATS
	TRACE_CPUPROFILER_EVENT_SCOPE(VulkanFragOutputStateLibTime);
#endif

	const VkGraphicsPipelineLibraryCreateInfoEXT LibraryInfo = {
		.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
		.pNext = &PipelineRenderingCreateInfo,
		.flags = VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_OUTPUT_INTERFACE_BIT_EXT
	};

	// Set default values for unused states
	VkPipelineColorBlendStateCreateInfo ColorBlendStateCreateInfo;
	ZeroVulkanStruct(ColorBlendStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
	ColorBlendStateCreateInfo.blendConstants[0] = 1.0f;
	ColorBlendStateCreateInfo.blendConstants[1] = 1.0f;
	ColorBlendStateCreateInfo.blendConstants[2] = 1.0f;
	ColorBlendStateCreateInfo.blendConstants[3] = 1.0f;

	VkPipelineMultisampleStateCreateInfo MultisampleStateCreateInfo;
	ZeroVulkanStruct(MultisampleStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);

	// See table for fragment output state: https://docs.vulkan.org/guide/latest/dynamic_state_map.html
	const VkDynamicState FragmentOutputStateDynamicStates[] = {
		VK_DYNAMIC_STATE_RASTERIZATION_SAMPLES_EXT,
		VK_DYNAMIC_STATE_ALPHA_TO_COVERAGE_ENABLE_EXT,
		VK_DYNAMIC_STATE_COLOR_BLEND_ENABLE_EXT,
		VK_DYNAMIC_STATE_COLOR_WRITE_MASK_EXT,
		VK_DYNAMIC_STATE_COLOR_BLEND_EQUATION_EXT
	};

	VkPipelineDynamicStateCreateInfo DynamicStateCreateInfo;
	ZeroVulkanStruct(DynamicStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
	DynamicStateCreateInfo.dynamicStateCount = UE_ARRAY_COUNT(FragmentOutputStateDynamicStates);
	DynamicStateCreateInfo.pDynamicStates = FragmentOutputStateDynamicStates;

	const VkPipelineCreateFlags2CreateInfo Flags2CreateInfo = {
	.sType = VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO,
	.pNext = &LibraryInfo,
	.flags = VK_PIPELINE_CREATE_2_LIBRARY_BIT_KHR |
		Device.GetBindlessDescriptorManager()->GetPipelineCreateFlag() |
		VK_PIPELINE_CREATE_2_RETAIN_LINK_TIME_OPTIMIZATION_INFO_BIT_EXT
	};

	VkGraphicsPipelineCreateInfo GraphicsPipelineCreateInfo;
	ZeroVulkanStruct(GraphicsPipelineCreateInfo, VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
	GraphicsPipelineCreateInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	GraphicsPipelineCreateInfo.pNext = &Flags2CreateInfo;
	GraphicsPipelineCreateInfo.flags = 0; // using VkPipelineCreateFlags2CreateInfo
	GraphicsPipelineCreateInfo.layout = Device.GetBindlessDescriptorManager()->GetPipelineLayout();
	GraphicsPipelineCreateInfo.pColorBlendState = &ColorBlendStateCreateInfo;
	GraphicsPipelineCreateInfo.pMultisampleState = &MultisampleStateCreateInfo;
	GraphicsPipelineCreateInfo.pDynamicState = &DynamicStateCreateInfo;

	VkPipeline FragmentOutputStatePipelineLibrary = VK_NULL_HANDLE;
	VERIFYVULKANRESULT(VulkanRHI::vkCreateGraphicsPipelines(Device.GetHandle(), VK_NULL_HANDLE, 1, &GraphicsPipelineCreateInfo, VULKAN_CPU_ALLOCATOR, &FragmentOutputStatePipelineLibrary));
	INC_DWORD_STAT(STAT_VulkanNumPSOs);

	FragmentOutputStatePipelineLibraries.Add(LibraryCRC, FragmentOutputStatePipelineLibrary);
	return FragmentOutputStatePipelineLibrary;
}

void FVulkanGraphicsPipelineLibraryManager::CreateSpecializedGraphicsPipelineLibrary(EVulkanPipelineCacheType CacheType, VkGraphicsPipelineCreateInfo& InCreateInfo, FVulkanShader* Shader)
{
	checkfSlow(InCreateInfo.stageCount == 1 && InCreateInfo.pStages != nullptr, TEXT("CreateSpecializedGraphicsPipelineLibrary should be called with a single stage to create shader pipeline libraries."));
	VkPipelineShaderStageCreateInfo* ShaderStageCreateInfo = const_cast<VkPipelineShaderStageCreateInfo*>(InCreateInfo.pStages);

	const FSpecializationConstantData& SpecializationConstantData = Shader->GetCodeHeader().SpecializationConstantData;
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
				ShaderStageCreateInfo->pSpecializationInfo = &SpecializationInfo;

				const VkPipeline SpecializedPipeline = CreateGraphicsPipelineLibrary(CacheType, InCreateInfo, Shader);
				const uint32 SpecConstHash = GetArrayHash(SpecValues.GetData(), SpecValues.Num());
				checkfSlow(!Shader->SpecializedPipelineLibraries.Contains(SpecConstHash), TEXT("Specialization constant hash collision!"));
				Shader->SpecializedPipelineLibraries.Add(SpecConstHash, SpecializedPipeline);
			}
		}
	};
	ProcessDimension(0);

	ShaderStageCreateInfo->pSpecializationInfo = nullptr;
}

VkPipeline FVulkanGraphicsPipelineLibraryManager::CreatePreRasterShaderLibrary(FVulkanShader* Shader, VkShaderStageFlagBits StageFlag)
{
	SCOPE_CYCLE_COUNTER(STAT_VulkanGPLPreRasterTime);

	if (StageFlag == VK_SHADER_STAGE_VERTEX_BIT)
	{
		INC_DWORD_STAT(STAT_VulkanNumVSLibs);
	}
	else if (StageFlag == VK_SHADER_STAGE_MESH_BIT_EXT)
	{
		INC_DWORD_STAT(STAT_VulkanNumMSLibs);
	}
	else
	{
		checkNoEntry();
	}

#if VULKAN_ENABLE_AGGRESSIVE_STATS
	TRACE_CPUPROFILER_EVENT_SCOPE_CONDITIONAL(VulkanVSLibTime, (StageFlag == VK_SHADER_STAGE_VERTEX_BIT));
	TRACE_CPUPROFILER_EVENT_SCOPE_CONDITIONAL(VulkanMSLibTime, (StageFlag == VK_SHADER_STAGE_MESH_BIT_EXT));
#endif

	const VkGraphicsPipelineLibraryCreateInfoEXT LibraryInfo = {
		.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
		.pNext = nullptr,
		.flags = VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT
	};

	FVulkanShader::FSpirvCode SpirvCode = Shader->GetSpirvCode();
	const VkShaderModuleCreateInfo ModuleCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.codeSize = (size_t)SpirvCode.GetCodeSizeInBytes(),
		.pCode = SpirvCode.GetCodeView().GetData()
	};

	ANSICHAR EntryPoint[24];
	Shader->GetEntryPoint(EntryPoint, 24);
	VkPipelineShaderStageCreateInfo ShaderStageCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
		.pNext = &ModuleCreateInfo,
		.flags = 0,
		.stage = StageFlag,
		.module = VK_NULL_HANDLE, // specified in pNext
		.pName = EntryPoint,
		.pSpecializationInfo = nullptr
	};

	// See table for pre-raster: https://docs.vulkan.org/guide/latest/dynamic_state_map.html
	const VkDynamicState PreRasterDynamicStates[] = {
		VK_DYNAMIC_STATE_DEPTH_BIAS,
		VK_DYNAMIC_STATE_CULL_MODE, // ext1
		VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT_EXT, // ext1
		VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT_EXT, // ext1
		VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE,  // ext2
		VK_DYNAMIC_STATE_POLYGON_MODE_EXT  // ext3
	};

	const VkPipelineDynamicStateCreateInfo DynamicStateCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.dynamicStateCount = UE_ARRAY_COUNT(PreRasterDynamicStates),
		.pDynamicStates = PreRasterDynamicStates
	};

	// These struct's important fields are dynamic, set the rest to the default
	VkPipelineRasterizationStateCreateInfo RasterizerState;
	FVulkanRasterizerState::ResetCreateInfo(RasterizerState);

	VkGraphicsPipelineCreateInfo GraphicsPipelineCreateInfo;
	ZeroVulkanStruct(GraphicsPipelineCreateInfo, VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
	GraphicsPipelineCreateInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	GraphicsPipelineCreateInfo.pNext = &LibraryInfo;
	GraphicsPipelineCreateInfo.flags = 0; // using VkPipelineCreateFlags2CreateInfo
	GraphicsPipelineCreateInfo.stageCount = 1;
	GraphicsPipelineCreateInfo.pStages = &ShaderStageCreateInfo;
	GraphicsPipelineCreateInfo.layout = Device.GetBindlessDescriptorManager()->GetPipelineLayout();
	GraphicsPipelineCreateInfo.pDynamicState = &DynamicStateCreateInfo;
	GraphicsPipelineCreateInfo.pRasterizationState = &RasterizerState;

	if (Shader->GetCodeHeader().SpecializationConstantData.Values.IsEmpty())
	{
		return CreateGraphicsPipelineLibrary(EVulkanPipelineCacheType::PreRasterShaders, GraphicsPipelineCreateInfo, Shader);
	}
	else
	{
		CreateSpecializedGraphicsPipelineLibrary(EVulkanPipelineCacheType::PreRasterShaders, GraphicsPipelineCreateInfo, Shader);
		return VK_NULL_HANDLE;
	}
}

VkPipeline FVulkanGraphicsPipelineLibraryManager::CreatePixelShaderLibrary(FVulkanShader* PixelShader)
{
	SCOPE_CYCLE_COUNTER(STAT_VulkanGPLFragmentTime);
	INC_DWORD_STAT(STAT_VulkanNumPSLibs);

#if VULKAN_ENABLE_AGGRESSIVE_STATS
	TRACE_CPUPROFILER_EVENT_SCOPE(VulkanPSLibTime);
#endif

	const VkRenderingInputAttachmentIndexInfo InputAttachmentIndexInfo = GetDefaultRenderingInputAttachmentIndexInfo((uint32)FVulkanShaderHeader::EAttachmentType::Count);

	const VkPipelineRenderingCreateInfo RenderingCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
		.pNext = &InputAttachmentIndexInfo,
		.viewMask = 0,  // :todo-jn: fill viewMask for multiview
		.colorAttachmentCount = 0, // not used
		.pColorAttachmentFormats = nullptr, // not used
		.depthAttachmentFormat = VK_FORMAT_UNDEFINED, // not used
		.stencilAttachmentFormat = VK_FORMAT_UNDEFINED // not used
	};

	const VkGraphicsPipelineLibraryCreateInfoEXT LibraryInfo = {
		.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
		.pNext = &RenderingCreateInfo,
		.flags = VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT
	};

	FVulkanShader::FSpirvCode SpirvCode = PixelShader->GetSpirvCode();
	const VkShaderModuleCreateInfo ModuleCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.codeSize = (size_t)SpirvCode.GetCodeSizeInBytes(),
		.pCode = SpirvCode.GetCodeView().GetData()
	};

	ANSICHAR EntryPoint[24];
	PixelShader->GetEntryPoint(EntryPoint, 24);
	VkPipelineShaderStageCreateInfo ShaderStageCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
		.pNext = &ModuleCreateInfo,
		.flags = 0,
		.stage = VK_SHADER_STAGE_FRAGMENT_BIT,
		.module = VK_NULL_HANDLE,  // specified in pNext chain
		.pName = EntryPoint,
		.pSpecializationInfo = nullptr
	};

	// See table for fragment shader: https://docs.vulkan.org/guide/latest/dynamic_state_map.html
	const VkDynamicState FragmentShaderDynamicStates[] = {
		VK_DYNAMIC_STATE_STENCIL_REFERENCE,
		VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
		VK_DYNAMIC_STATE_STENCIL_WRITE_MASK,
		VK_DYNAMIC_STATE_DEPTH_BOUNDS,
		VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE, // ext1
		VK_DYNAMIC_STATE_STENCIL_OP, // ext1
		VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, // ext1
		VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE, // ext1
		VK_DYNAMIC_STATE_DEPTH_BOUNDS_TEST_ENABLE, // ext1
		VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, // ext1
		VK_DYNAMIC_STATE_RASTERIZATION_SAMPLES_EXT, // ext3
		VK_DYNAMIC_STATE_ALPHA_TO_COVERAGE_ENABLE_EXT // ext3
	};

	const VkPipelineDynamicStateCreateInfo DynamicStateCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
		.pNext = nullptr,
		.flags = 0,
		.dynamicStateCount = UE_ARRAY_COUNT(FragmentShaderDynamicStates),
		.pDynamicStates = FragmentShaderDynamicStates
	};

	// These struct's important fields are dynamic, set the rest to the default
	VkPipelineMultisampleStateCreateInfo MultisampleStateCreateInfo;
	ZeroVulkanStruct(MultisampleStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
	VkPipelineDepthStencilStateCreateInfo DepthStencilStateCreateInfo;
	ZeroVulkanStruct(DepthStencilStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);

	VkGraphicsPipelineCreateInfo GraphicsPipelineCreateInfo;
	ZeroVulkanStruct(GraphicsPipelineCreateInfo, VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
	GraphicsPipelineCreateInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	GraphicsPipelineCreateInfo.pNext = &LibraryInfo;
	GraphicsPipelineCreateInfo.flags = 0; // using VkPipelineCreateFlags2CreateInfo
	GraphicsPipelineCreateInfo.stageCount = 1;
	GraphicsPipelineCreateInfo.pStages = &ShaderStageCreateInfo;
	GraphicsPipelineCreateInfo.pMultisampleState = &MultisampleStateCreateInfo;
	GraphicsPipelineCreateInfo.pDepthStencilState = &DepthStencilStateCreateInfo;
	GraphicsPipelineCreateInfo.layout = Device.GetBindlessDescriptorManager()->GetPipelineLayout();
	GraphicsPipelineCreateInfo.pDynamicState = &DynamicStateCreateInfo;

	if (PixelShader->GetCodeHeader().SpecializationConstantData.Values.IsEmpty())
	{
		return CreateGraphicsPipelineLibrary(EVulkanPipelineCacheType::FragmentShader, GraphicsPipelineCreateInfo, PixelShader);
	}
	else
	{
		CreateSpecializedGraphicsPipelineLibrary(EVulkanPipelineCacheType::FragmentShader, GraphicsPipelineCreateInfo, PixelShader);
		return VK_NULL_HANDLE;
	}
}

VkPipeline FVulkanGraphicsPipelineLibraryManager::CreateComputePipeline(FVulkanComputePipelineState& ComputePipelineState, VkComputePipelineCreateInfo& InCreateInfo)
{
	checkfSlow(!FindPNext<VkPipelineCreateFlags2CreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO, InCreateInfo.pNext),
		TEXT("VkPipelineCreateFlags2CreateInfo should not be added to pNext chain."));

	FVulkanShader* Shader = ComputePipelineState.GetComputeShader();
	TArrayView<FVulkanShader*> ShaderView(&Shader, 1);

	VkPipelineCreateFlags2CreateInfo Flags2CreateInfo = {
			.sType = VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO,
			.pNext = nullptr,
			.flags = InCreateInfo.flags | Device.GetBindlessDescriptorManager()->GetPipelineCreateFlag()
	};
	InCreateInfo.flags = 0;

	// Add flags to pNext and remove them when we're done
	AddToPNext(InCreateInfo, Flags2CreateInfo);
	ON_SCOPE_EXIT
	{
		InCreateInfo.pNext = Flags2CreateInfo.pNext;
	};

	return FindOrCreatePipeline(EVulkanPipelineCacheType::ComputePipeline, InCreateInfo, Flags2CreateInfo, ShaderView);
}
