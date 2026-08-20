// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	VulkanPipelineBinaryCache.cpp: VK_KHR_pipeline_binary based cache for the
	graphics pipeline library code paths.
=============================================================================*/

#include "VulkanPipelineBinaryCache.h"
#include "VulkanRHIPrivate.h"
#include "VulkanDevice.h"
#include "VulkanPipeline.h"
#include "VulkanBindlessDescriptorManager.h"
#include "VulkanSerialization.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeRWLock.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "GlobalShader.h"  // For FNullPS

int32 GVulkanPipelineBinaryCacheMode = (int32)EVulkanPipelineBinaryCacheMode::Disabled;
static FAutoConsoleVariableRef GVulkanPipelineBinaryCacheModeCVar(
	TEXT("r.Vulkan.PipelineBinaryCache.Mode"),
	GVulkanPipelineBinaryCacheMode,
	TEXT("Selects which elements the VK_KHR_pipeline_binary based cache stores for the graphics pipeline library code paths.\n")
	TEXT("0: Disabled, nothing is cached (default)\n")
	TEXT("1: Cache everything: shader libraries, optimized graphics pipelines and compute pipelines\n")
	TEXT("2: Cache the shader libraries only (includes compute shaders)\n")
	TEXT("3: Cache the complete pipelines only: fully optimized graphics and compute"),
	ECVF_ReadOnly
);

static int32 GVulkanPipelineBinaryCacheMaxSizeMB = 1024;
static FAutoConsoleVariableRef GVulkanPipelineBinaryCacheMaxSizeMBCVar(
	TEXT("r.Vulkan.PipelineBinaryCache.MaxSizeMB"),
	GVulkanPipelineBinaryCacheMaxSizeMB,
	TEXT("Total size budget in MB across all pipeline binary caches. Least recently used entries\n")
	TEXT("are evicted when the total exceeds this budget. (default: 1024)"),
	ECVF_ReadOnly
);

static int32 GVulkanPipelineBinaryCacheAutoSaveInterval = 60;
static FAutoConsoleVariableRef GVulkanPipelineBinaryCacheAutoSaveIntervalCVar(
	TEXT("r.Vulkan.PipelineBinaryCache.AutoSaveIntervalSeconds"),
	GVulkanPipelineBinaryCacheAutoSaveInterval,
	TEXT("Minimum time in seconds between automatic saves of dirty pipeline binary caches.\n")
	TEXT("0 disables autosave, caches are then only saved at shutdown. (default: 60)"),
	ECVF_ReadOnly
);

static int32 GVulkanPipelineBinaryCachePruneStaleFiles = 1;
static FAutoConsoleVariableRef GVulkanPipelineBinaryCachePruneStaleFilesCVar(
	TEXT("r.Vulkan.PipelineBinaryCache.PruneStaleFiles"),
	GVulkanPipelineBinaryCachePruneStaleFiles,
	TEXT("Controls the deletion of stale pipeline binary cache files at startup.\n")
	TEXT("0: Never delete cache files\n")
	TEXT("1: Delete all cache files that do not match the current device and global key (default)\n")
	TEXT("2: Only delete outdated cache files belonging to the current vendor/device id, keeping caches of other GPUs in the system"),
	ECVF_ReadOnly
);

static TAutoConsoleVariable<int32> GVulkanGraphicPipelineLibraryLinkingModeCvar(
	TEXT("r.Vulkan.GraphicPipelineLibraryLinkingMode"),
	2,
	TEXT("0 to disable link time optimization (faster on CPU, slower on GPU).\n")
	TEXT("1 to enable link time optimization (slower on CPU, faster on GPU).\n")
	TEXT("2 to create unoptimized pipeline on first use, but replace it eventually with optimized pipeline. (default)\n"),
	ECVF_ReadOnly
);

DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Binary Cache Hits"), STAT_VulkanPipelineBinaryCacheHits, STATGROUP_VulkanGraphicPipelineLibs);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Binary Cache Misses"), STAT_VulkanPipelineBinaryCacheMisses, STATGROUP_VulkanGraphicPipelineLibs);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Binary Cache Evictions"), STAT_VulkanPipelineBinaryCacheEvictions, STATGROUP_VulkanGraphicPipelineLibs);

DECLARE_CYCLE_STAT(TEXT("PreRaster Lib Time"), STAT_VulkanGPLPreRasterTime, STATGROUP_VulkanGraphicPipelineLibs);
DECLARE_CYCLE_STAT(TEXT("Fragment Lib Time"), STAT_VulkanGPLFragmentTime, STATGROUP_VulkanGraphicPipelineLibs);
DECLARE_CYCLE_STAT(TEXT("FastLink Time"), STAT_VulkanGPLFastLinkTime, STATGROUP_VulkanGraphicPipelineLibs);
DECLARE_CYCLE_STAT(TEXT("Optimized Time"), STAT_VulkanGPLOptimizedTime, STATGROUP_VulkanGraphicPipelineLibs);

static const TCHAR* GVulkanPipelineBinaryCacheNames[] =
{
//	TEXT("VertexInput"),
	TEXT("PreRasterShaders"),
	TEXT("FragmentShader"),
//	TEXT("FragmentOutput"),
	TEXT("OptimizedPipeline"),
	TEXT("ComputePipeline")
};
static_assert(UE_ARRAY_COUNT(GVulkanPipelineBinaryCacheNames) == (int32)EVulkanPipelineBinaryCacheType::Count, "Cache name table out of sync with EVulkanPipelineBinaryCacheType!");

static constexpr uint32 GVulkanPipelineBinaryCacheMagic = 0x42504B56; // 'VKPB'
static constexpr uint32 GVulkanPipelineBinaryCacheVersion = 2;  // v2: binaries are stored deduplicated, entries reference them by key

FVulkanPipelineBinaryCacheManager::FVulkanPipelineBinaryCacheManager(FVulkanDevice& InDevice)
	: Device(InDevice)
	, CacheFolder(FPaths::ProjectSavedDir() / TEXT("RHICache") / GVulkanRHI->GetName())
{
	FMemory::Memzero(GlobalKey);
}

FVulkanPipelineBinaryCacheManager::~FVulkanPipelineBinaryCacheManager()
{
	if (LastOptimizedPipelineTask.IsValid() && !LastOptimizedPipelineTask->IsComplete())
	{
		LastOptimizedPipelineTask->Wait();
	}

	if (VertexInputPipelineLibraryVS)
	{
		VulkanRHI::vkDestroyPipeline(Device.GetHandle(), VertexInputPipelineLibraryVS, VULKAN_CPU_ALLOCATOR);
		VertexInputPipelineLibraryVS = VK_NULL_HANDLE;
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

void FVulkanPipelineBinaryCacheManager::InitAndLoad()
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

	if (Device.SupportsGraphicPipelineLibraries())
	{
		CreateVertexInputLibraries();
		CreateEmptyFragmentStageLibrary();
	}

	bEnabled = (GVulkanPipelineBinaryCacheMode != 0) && Device.SupportsGraphicPipelineLibraries();

	if (!bEnabled)
	{
		return;
	}

	// The global key validates that stored pipeline and binary keys are still usable on this device.
	VkPipelineBinaryKeyKHR VulkanGlobalKey;
	ZeroVulkanStruct(VulkanGlobalKey, VK_STRUCTURE_TYPE_PIPELINE_BINARY_KEY_KHR);
	if (IsRHIDeviceNVIDIA())
	{
		// :todo-jn: Nvidia drivers have an issue with global key queries, use pipelineUUID until a fix is released
		static_assert(VK_UUID_SIZE <= VK_MAX_PIPELINE_BINARY_KEY_SIZE_KHR, "PipelineUUID can't be used as key.");
		FMemory::Memcpy(VulkanGlobalKey.key, Device.GetDeviceProperties().pipelineCacheUUID, VK_UUID_SIZE);
		VulkanGlobalKey.keySize = VK_UUID_SIZE;
	}
	else
	{
		const VkResult KeyResult = VulkanRHI::vkGetPipelineKeyKHR(Device.GetHandle(), nullptr, &VulkanGlobalKey);
		if (KeyResult != VK_SUCCESS)
		{
			UE_LOGF(LogVulkanRHI, Warning, "FVulkanPipelineBinaryCacheManager: failed to retrieve the device global key (%d), pipeline binary cache disabled.", KeyResult);
			bEnabled = false;
			return;
		}
	}
	GlobalKey = FPipelineKey(VulkanGlobalKey);
	UE_LOGF(LogVulkanRHI, Display, "FVulkanPipelineBinaryCacheManager: device global key is %ls", *BytesToHex(GlobalKey.Key, GlobalKey.KeySize));

	PruneStaleCacheFiles();

	for (int32 CacheTypeIndex = 0; CacheTypeIndex < (int32)EVulkanPipelineBinaryCacheType::Count; ++CacheTypeIndex)
	{
		if (IsCacheTypeEnabled((EVulkanPipelineBinaryCacheType)CacheTypeIndex))
		{
			LoadCacheFile((EVulkanPipelineBinaryCacheType)CacheTypeIndex);
		}
	}

	EvictLeastRecentlyUsed();

	LastSaveTime = FPlatformTime::Seconds();
}

bool FVulkanPipelineBinaryCacheManager::IsCacheTypeEnabled(EVulkanPipelineBinaryCacheType CacheType) const
{
	if (!bEnabled)
	{
		return false;
	}

	switch (CacheType)
	{
	case EVulkanPipelineBinaryCacheType::PreRasterShaders:
	case EVulkanPipelineBinaryCacheType::FragmentShader:
		// Cache shader libraries in mode 1=All or 2=LibrariesOnly
		return (GVulkanPipelineBinaryCacheMode == (int32)EVulkanPipelineBinaryCacheMode::CacheAll) || (GVulkanPipelineBinaryCacheMode == (int32)EVulkanPipelineBinaryCacheMode::ShaderLibrariesOnly);
	case EVulkanPipelineBinaryCacheType::OptimizedPipeline:
		// Cache complete pipelines in mode 1=All or 3=OptimizedOnly
		return (GVulkanPipelineBinaryCacheMode == (int32)EVulkanPipelineBinaryCacheMode::CacheAll) || (GVulkanPipelineBinaryCacheMode == (int32)EVulkanPipelineBinaryCacheMode::OptimizedPipelinesOnly);
	case EVulkanPipelineBinaryCacheType::ComputePipeline:
		// Cache compute when individual shaders or full pipelines are cached
		return (GVulkanPipelineBinaryCacheMode == (int32)EVulkanPipelineBinaryCacheMode::CacheAll) || 
			(GVulkanPipelineBinaryCacheMode == (int32)EVulkanPipelineBinaryCacheMode::ShaderLibrariesOnly) || 
			(GVulkanPipelineBinaryCacheMode == (int32)EVulkanPipelineBinaryCacheMode::OptimizedPipelinesOnly);
	default:
		checkNoEntry();
		return false;
	}
}

FString FVulkanPipelineBinaryCacheManager::GetCacheFilename(EVulkanPipelineBinaryCacheType CacheType) const
{
	const VkPhysicalDeviceProperties& DeviceProperties = Device.GetDeviceProperties();
	return CacheFolder / FString::Printf(TEXT("%s.vkpb.%x.%x.%s"),
		GVulkanPipelineBinaryCacheNames[(int32)CacheType], DeviceProperties.vendorID, DeviceProperties.deviceID, *BytesToHex(GlobalKey.Key, GlobalKey.KeySize));
}

void FVulkanPipelineBinaryCacheManager::PruneStaleCacheFiles()
{
	if (GVulkanPipelineBinaryCachePruneStaleFiles == 0)
	{
		return;
	}

	// In device-only mode the prefix includes the vendor/device id, so caches created by
	// other GPUs in the system survive a GPU switch.
	const VkPhysicalDeviceProperties& DeviceProperties = Device.GetDeviceProperties();
	const FString PrefixSuffix = (GVulkanPipelineBinaryCachePruneStaleFiles == 2)
		? FString::Printf(TEXT(".vkpb.%x.%x."), DeviceProperties.vendorID, DeviceProperties.deviceID)
		: FString(TEXT(".vkpb."));

	TArray<FString> FoundFiles;
	IFileManager::Get().FindFiles(FoundFiles, *(CacheFolder / TEXT("*.vkpb.*")), true, false);

	for (const FString& FoundFile : FoundFiles)
	{
		for (int32 CacheTypeIndex = 0; CacheTypeIndex < (int32)EVulkanPipelineBinaryCacheType::Count; ++CacheTypeIndex)
		{
			const FString Prefix = GVulkanPipelineBinaryCacheNames[CacheTypeIndex] + PrefixSuffix;
			const FString ExpectedLeafName = FPaths::GetCleanFilename(GetCacheFilename((EVulkanPipelineBinaryCacheType)CacheTypeIndex));
			if (FoundFile.StartsWith(Prefix) && (FoundFile != ExpectedLeafName))
			{
				UE_LOGF(LogVulkanRHI, Display, "FVulkanPipelineBinaryCacheManager: deleting stale cache file '%ls'", *FoundFile);
				IFileManager::Get().Delete(*(CacheFolder / FoundFile));
				break;
			}
		}
	}
}

void FVulkanPipelineBinaryCacheManager::LoadCacheFile(EVulkanPipelineBinaryCacheType CacheType)
{
	const FString Filename = GetCacheFilename(CacheType);

	TArray<uint8> FileData;
	if (!FFileHelper::LoadFileToArray(FileData, *Filename, FILEREAD_Silent))
	{
		return;
	}

	FCache& Cache = Caches[(int32)CacheType];
	FMemoryReader Ar(FileData);

	auto DiscardCache = [&]()
	{
		UE_LOGF(LogVulkanRHI, Warning, "FVulkanPipelineBinaryCacheManager: discarding invalid cache file '%ls'", *Filename);
		FRWScopeLock WriteLock(Cache.Lock, SLT_Write);
		for (const auto& Pair : Cache.Binaries)
		{
			TotalCacheSize -= Pair.Value->GetSize();
		}
		Cache.Binaries.Empty();
		Cache.Entries.Empty();
	};

	uint32 Magic = 0;
	uint32 Version = 0;
	uint32 BinaryCount = 0;
	uint32 EntryCount = 0;
	Ar << Magic << Version << BinaryCount << EntryCount;
	if (Ar.IsError() || (Magic != GVulkanPipelineBinaryCacheMagic) || (Version != GVulkanPipelineBinaryCacheVersion))
	{
		DiscardCache();
		return;
	}

	uint64 LoadedBytes = 0;
	for (uint32 BinaryIndex = 0; BinaryIndex < BinaryCount; ++BinaryIndex)
	{
		TUniquePtr<FBinaryBlob> Blob = MakeUnique<FBinaryBlob>();
		uint64 DataSize = 0;
		Ar << Blob->BinaryKey.KeySize;
		if (Ar.IsError() || (Blob->BinaryKey.KeySize > VK_MAX_PIPELINE_BINARY_KEY_SIZE_KHR))
		{
			DiscardCache();
			return;
		}
		Ar.Serialize(Blob->BinaryKey.Key, Blob->BinaryKey.KeySize);
		Ar << DataSize;
		if (Ar.IsError() || (DataSize > (uint64)FileData.Num()))
		{
			DiscardCache();
			return;
		}
		Blob->Data.SetNumUninitialized(DataSize);
		Ar.Serialize(Blob->Data.GetData(), DataSize);
		if (Ar.IsError())
		{
			DiscardCache();
			return;
		}

		LoadedBytes += Blob->GetSize();
		TotalCacheSize += Blob->GetSize();

		const FPipelineKey BinaryKey = Blob->BinaryKey;
		FRWScopeLock WriteLock(Cache.Lock, SLT_Write);
		Cache.Binaries.Add(BinaryKey, MoveTemp(Blob));
	}

	for (uint32 EntryIndex = 0; EntryIndex < EntryCount; ++EntryIndex)
	{
		FPipelineKey PipelineKey;
		uint64 LastUsedTicks = 0;
		uint32 ReferencedBinaryCount = 0;
		Ar << PipelineKey.KeySize;
		if (Ar.IsError() || (PipelineKey.KeySize > VK_MAX_PIPELINE_BINARY_KEY_SIZE_KHR))
		{
			DiscardCache();
			return;
		}
		Ar.Serialize(PipelineKey.Key, PipelineKey.KeySize);
		Ar << LastUsedTicks << ReferencedBinaryCount;
		if (Ar.IsError() || ((uint64)ReferencedBinaryCount * sizeof(FPipelineKey::KeySize) > (uint64)FileData.Num()))
		{
			DiscardCache();
			return;
		}

		TUniquePtr<FCacheEntry> Entry = MakeUnique<FCacheEntry>();
		Entry->LastUsedTicks = LastUsedTicks;
		Entry->ReferencedBinaries.SetNum(ReferencedBinaryCount);
		for (FPipelineKey& BinaryKey : Entry->ReferencedBinaries)
		{
			Ar << BinaryKey.KeySize;
			if (Ar.IsError() || (BinaryKey.KeySize > VK_MAX_PIPELINE_BINARY_KEY_SIZE_KHR))
			{
				DiscardCache();
				return;
			}
			Ar.Serialize(BinaryKey.Key, BinaryKey.KeySize);
		}
		if (Ar.IsError())
		{
			DiscardCache();
			return;
		}

		bool bResolvedAllBinaries = true;
		{
			FRWScopeLock WriteLock(Cache.Lock, SLT_Write);
			for (const FPipelineKey& BinaryKey : Entry->ReferencedBinaries)
			{
				if (TUniquePtr<FBinaryBlob>* FoundBlob = Cache.Binaries.Find(BinaryKey))
				{
					++(*FoundBlob)->NumReferences;
				}
				else
				{
					bResolvedAllBinaries = false;
					break;
				}
			}
			if (bResolvedAllBinaries)
			{
				Cache.Entries.Add(PipelineKey, MoveTemp(Entry));
			}
		}
		if (!bResolvedAllBinaries)
		{
			DiscardCache();
			return;
		}
	}

	// Drop blobs the file did not pair with any entry so they can't linger unreferenced
	{
		FRWScopeLock WriteLock(Cache.Lock, SLT_Write);
		for (auto It = Cache.Binaries.CreateIterator(); It; ++It)
		{
			if (It->Value->NumReferences == 0)
			{
				TotalCacheSize -= It->Value->GetSize();
				LoadedBytes -= It->Value->GetSize();
				It.RemoveCurrent();
			}
		}
	}

	UE_LOGF(LogVulkanRHI, Display, "FVulkanPipelineBinaryCacheManager: loaded %d entries referencing %d binaries from '%ls' (%.2f MiB)", EntryCount, BinaryCount, *Filename, (float)LoadedBytes / (1024.0f*1024.0f));
}

void FVulkanPipelineBinaryCacheManager::SaveCacheFile(EVulkanPipelineBinaryCacheType CacheType)
{
	FCache& Cache = Caches[(int32)CacheType];

	// Cleared before serializing: entries added while we hold the read lock will re-mark it.
	Cache.bDirty = false;

	TArray<uint8> FileData;
	FMemoryWriter Ar(FileData);
	uint32 EntryCount = 0;
	uint32 BinaryCount = 0;
	uint64 UniqueBytes = 0;
	uint64 ReferencedBytes = 0;
	{
		FRWScopeLock ReadLock(Cache.Lock, SLT_ReadOnly);
		EntryCount = Cache.Entries.Num();
		BinaryCount = Cache.Binaries.Num();

		uint32 Magic = GVulkanPipelineBinaryCacheMagic;
		uint32 Version = GVulkanPipelineBinaryCacheVersion;
		Ar << Magic << Version << BinaryCount << EntryCount;

		for (auto& Pair : Cache.Binaries)
		{
			FBinaryBlob& Blob = *Pair.Value;
			UniqueBytes += Blob.GetSize();
			ReferencedBytes += Blob.GetSize() * Blob.NumReferences;
			uint64 DataSize = Blob.Data.Num();
			Ar << Blob.BinaryKey.KeySize;
			Ar.Serialize(Blob.BinaryKey.Key, Blob.BinaryKey.KeySize);
			Ar << DataSize;
			Ar.Serialize(Blob.Data.GetData(), DataSize);
		}

		for (auto& Pair : Cache.Entries)
		{
			FPipelineKey PipelineKey = Pair.Key;
			uint64 LastUsedTicks = Pair.Value->LastUsedTicks.load(std::memory_order_relaxed);
			uint32 ReferencedBinaryCount = Pair.Value->ReferencedBinaries.Num();
			Ar << PipelineKey.KeySize;
			Ar.Serialize(PipelineKey.Key, PipelineKey.KeySize);
			Ar << LastUsedTicks << ReferencedBinaryCount;
			for (FPipelineKey& BinaryKey : Pair.Value->ReferencedBinaries)
			{
				Ar << BinaryKey.KeySize;
				Ar.Serialize(BinaryKey.Key, BinaryKey.KeySize);
			}
		}
	}

	const FString Filename = GetCacheFilename(CacheType);
	const FString TempFilename = Filename + TEXT(".tmp");
	if (FFileHelper::SaveArrayToFile(FileData, *TempFilename) && IFileManager::Get().Move(*Filename, *TempFilename))
	{
		auto BytesToMiB = [](uint64 Bytes)
		{
			return (float)Bytes / (1024.0f * 1024.0f);
		};

		UE_LOGF(LogVulkanRHI, Display, "FVulkanPipelineBinaryCacheManager: saved %d entries referencing %d binaries to '%ls' (FileSize=%.2f MiB, UniqueBlobs=%.2f MiB, ReferencedBlobs=%.2f MiB)",
			EntryCount, BinaryCount, *Filename, BytesToMiB(FileData.Num()), BytesToMiB(UniqueBytes), BytesToMiB(ReferencedBytes));
	}
	else
	{
		UE_LOGF(LogVulkanRHI, Error, "FVulkanPipelineBinaryCacheManager: failed to save cache file '%ls'", *Filename);
		Cache.bDirty = true;
	}
}

void FVulkanPipelineBinaryCacheManager::Save()
{
	if (!bEnabled)
	{
		return;
	}

	for (int32 CacheTypeIndex = 0; CacheTypeIndex < (int32)EVulkanPipelineBinaryCacheType::Count; ++CacheTypeIndex)
	{
		if (Caches[CacheTypeIndex].bDirty)
		{
			SaveCacheFile((EVulkanPipelineBinaryCacheType)CacheTypeIndex);
		}
	}

	LastSaveTime = FPlatformTime::Seconds();
}

void FVulkanPipelineBinaryCacheManager::Tick()
{
	if (!bEnabled || (GVulkanPipelineBinaryCacheAutoSaveInterval <= 0))
	{
		return;
	}

	if ((FPlatformTime::Seconds() - LastSaveTime) < (double)GVulkanPipelineBinaryCacheAutoSaveInterval)
	{
		return;
	}

	bool bAnyDirty = false;
	for (const FCache& Cache : Caches)
	{
		bAnyDirty |= Cache.bDirty.load(std::memory_order_relaxed);
	}

	if (bAnyDirty)
	{
		Save();
	}
}


template <typename TPipelineCreateInfo>
VkPipeline FVulkanPipelineBinaryCacheManager::FindPipeline(EVulkanPipelineBinaryCacheType CacheType, TPipelineCreateInfo& CreateInfo, const FPipelineKey& PipelineKey, TArrayView<FVulkanShader*> ShaderRefs)
{
	FCache& Cache = Caches[(int32)CacheType];

	bool bInvalidEntry = false;
	{
		// The read lock is held across the pipeline creation so eviction can't free the blobs the driver reads.
		FRWScopeLock ReadLock(Cache.Lock, SLT_ReadOnly);
		if (const TUniquePtr<FCacheEntry>* FoundEntry = Cache.Entries.Find(PipelineKey))
		{
			// Not verified on purpose: rejected binaries fall back to a recapture below
			const VkPipeline Pipeline = CreateFromBinaries(Cache, **FoundEntry, CreateInfo, ShaderRefs);
			if (Pipeline != VK_NULL_HANDLE)
			{
				(*FoundEntry)->LastUsedTicks.store(FDateTime::UtcNow().GetTicks(), std::memory_order_relaxed);
				INC_DWORD_STAT(STAT_VulkanPipelineBinaryCacheHits);
				INC_DWORD_STAT(STAT_VulkanNumPSOs);
				return Pipeline;
			}
			bInvalidEntry = true;
		}
	}

	if (bInvalidEntry)
	{
		UE_LOGF(LogVulkanRHI, Verbose, "FVulkanPipelineBinaryCacheManager: stored binaries were rejected, recapturing %s entry", TCHAR_TO_ANSI(GVulkanPipelineBinaryCacheNames[(int32)CacheType]));
		FRWScopeLock WriteLock(Cache.Lock, SLT_Write);
		TUniquePtr<FCacheEntry> RemovedEntry;
		if (Cache.Entries.RemoveAndCopyValue(PipelineKey, RemovedEntry))
		{
			ReleaseBinaryReferences(Cache, *RemovedEntry);
			Cache.bDirty = true;
		}
	}

	return VK_NULL_HANDLE;
}


struct FLinkedGraphicsPipelineCreateInfo
{
	TArray<VkPipeline, TInlineAllocator<ShaderStage::NumGraphicsStages>> Libraries;
	VkPipelineLibraryCreateInfoKHR LibraryCreateInfo;
	VkPipelineCreateFlags2CreateInfo Flags2CreateInfo;
	VkGraphicsPipelineCreateInfo LinkedPipelineCreateInfo;

	FLinkedGraphicsPipelineCreateInfo(FVulkanDevice& Device, FVulkanGraphicsPipelineState& GraphicsPipelineState)
	{
		FVulkanPipelineBinaryCacheManager* Mgr = Device.GetPipelineBinaryCacheManager();

		if (VkPipeline MeshLibrary = GraphicsPipelineState.GetPipelineLibrary(ShaderStage::Mesh))
		{
			Libraries.Add(Mgr->VertexInputPipelineLibraryMS);
			Libraries.Add(MeshLibrary);
		}
		else if (VkPipeline VertexLibrary = GraphicsPipelineState.GetPipelineLibrary(ShaderStage::Vertex))
		{
			Libraries.Add(Mgr->VertexInputPipelineLibraryVS);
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

VkPipeline FVulkanPipelineBinaryCacheManager::LinkGraphicsPipeline(FVulkanGraphicsPipelineState& GraphicsPipelineState)
{
	VkPipeline Pipeline = VK_NULL_HANDLE;

	FLinkedGraphicsPipelineCreateInfo CreateInfo(Device, GraphicsPipelineState);
	TStaticArray<FVulkanShader*, ShaderStage::NumGraphicsStages> ShaderArray = GraphicsPipelineState.GetShaderArray();

	// Early out if optimized pipelines are not cached or will never be created (don't need to generate a key for them)
	if (!IsCacheTypeEnabled(EVulkanPipelineBinaryCacheType::OptimizedPipeline) || (GraphicPipelineLibraryLinkingMode == 0))
	{
		if (GraphicPipelineLibraryLinkingMode == 1)
		{
			CreateInfo.Flags2CreateInfo.flags |= VK_PIPELINE_CREATE_2_LINK_TIME_OPTIMIZATION_BIT_EXT;
		}

		{
			CONDITIONAL_SCOPE_CYCLE_COUNTER(STAT_VulkanGPLFastLinkTime, (CreateInfo.Flags2CreateInfo.flags & VK_PIPELINE_CREATE_2_LINK_TIME_OPTIMIZATION_BIT_EXT) == 0);
			CONDITIONAL_SCOPE_CYCLE_COUNTER(STAT_VulkanGPLOptimizedTime, (CreateInfo.Flags2CreateInfo.flags & VK_PIPELINE_CREATE_2_LINK_TIME_OPTIMIZATION_BIT_EXT) != 0);
			Pipeline = WrappedCreateGraphicsPipelines(CreateInfo.LinkedPipelineCreateInfo, ShaderArray);
		}

		if (GraphicPipelineLibraryLinkingMode == 2)
		{
			DispatchReplacementTask(GraphicsPipelineState, Pipeline, {});
		}

		INC_DWORD_STAT(STAT_VulkanNumPSOs);
		return Pipeline;
	}

	// Add the optimized flag for the lookup in the cache
	CreateInfo.Flags2CreateInfo.flags |= VK_PIPELINE_CREATE_2_LINK_TIME_OPTIMIZATION_BIT_EXT;

	// Key the lookup on the pristine create info, before any capture or binary structs are chained in.
	const VkPipelineCreateInfoKHR WrappedCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_CREATE_INFO_KHR,
		.pNext = &CreateInfo.LinkedPipelineCreateInfo
	};

	VkPipelineBinaryKeyKHR VulkanPipelineKey;
	ZeroVulkanStruct(VulkanPipelineKey, VK_STRUCTURE_TYPE_PIPELINE_BINARY_KEY_KHR);
	if (VulkanRHI::vkGetPipelineKeyKHR(Device.GetHandle(), &WrappedCreateInfo, &VulkanPipelineKey) != VK_SUCCESS)
	{
		Pipeline = WrappedCreateGraphicsPipelines(CreateInfo.LinkedPipelineCreateInfo, ShaderArray);
		INC_DWORD_STAT(STAT_VulkanNumPSOs);
		return Pipeline;
	}
	const FPipelineKey PipelineKey(VulkanPipelineKey);

	// Look for the fully optimized pipeline first
	Pipeline = FindPipeline(EVulkanPipelineBinaryCacheType::OptimizedPipeline, CreateInfo.LinkedPipelineCreateInfo, PipelineKey, ShaderArray);
	if (Pipeline != VK_NULL_HANDLE)
	{
		return Pipeline;
	}

	FCache& Cache = Caches[(int32)EVulkanPipelineBinaryCacheType::OptimizedPipeline];
	if (GraphicPipelineLibraryLinkingMode == 1)
	{
		// Create and store the pipeline
		Pipeline = CreateAndCapture(Cache, PipelineKey, CreateInfo.LinkedPipelineCreateInfo, CreateInfo.Flags2CreateInfo, ShaderArray);
		INC_DWORD_STAT(STAT_VulkanNumPSOs);
	}
	else if (GraphicPipelineLibraryLinkingMode == 2)
	{
		// Create the fast linked pipeline that will be returned and used right away
		CreateInfo.Flags2CreateInfo.flags &= ~VK_PIPELINE_CREATE_2_LINK_TIME_OPTIMIZATION_BIT_EXT;
		Pipeline = WrappedCreateGraphicsPipelines(CreateInfo.LinkedPipelineCreateInfo, ShaderArray);
		INC_DWORD_STAT(STAT_VulkanNumPSOs);

		DispatchReplacementTask(GraphicsPipelineState, Pipeline, PipelineKey);
	}

	return Pipeline;
}

void FVulkanPipelineBinaryCacheManager::DispatchReplacementTask(FVulkanGraphicsPipelineState& GraphicsPipelineState, const VkPipeline FastLinkedPipeline, const FPipelineKey& PipelineKey)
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

			FCache& Cache = Caches[(int32)EVulkanPipelineBinaryCacheType::OptimizedPipeline];

			VkPipeline OptimizedPipeline;
			if (PipelineKey.KeySize > 0)
			{
				OptimizedPipeline = CreateAndCapture(Cache, PipelineKey, AsyncCreateInfo.LinkedPipelineCreateInfo, AsyncCreateInfo.Flags2CreateInfo, PipelineStateRef->GetShaderArray());
			}
			else
			{
				OptimizedPipeline = WrappedCreateGraphicsPipelines(AsyncCreateInfo.LinkedPipelineCreateInfo, PipelineStateRef->GetShaderArray());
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

VkPipeline FVulkanPipelineBinaryCacheManager::CreateGraphicsPipelineLibrary(EVulkanPipelineBinaryCacheType CacheType, const VkGraphicsPipelineCreateInfo& InCreateInfo, FVulkanShader* Shader)
{
	checkfSlow(!FindPNext<VkPipelineCreateFlags2CreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO, InCreateInfo.pNext),
		TEXT("VkPipelineCreateFlags2CreateInfo should not be added to pNext chain libraries are created with a standard set of flags."));

	TArrayView<FVulkanShader*> ShaderView(&Shader, 1);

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

	VkPipeline Pipeline = VK_NULL_HANDLE;

	if (!IsCacheTypeEnabled(CacheType))
	{
		Pipeline = WrappedCreateGraphicsPipelines(CreateInfo, ShaderView);
		INC_DWORD_STAT(STAT_VulkanNumPSOs);
		return Pipeline;
	}

	// Key the lookup on the pristine create info, before any capture or binary structs are chained in.
	const VkPipelineCreateInfoKHR WrappedCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_CREATE_INFO_KHR,
		.pNext = &CreateInfo
	};

	VkPipelineBinaryKeyKHR VulkanPipelineKey;
	ZeroVulkanStruct(VulkanPipelineKey, VK_STRUCTURE_TYPE_PIPELINE_BINARY_KEY_KHR);
	if (VulkanRHI::vkGetPipelineKeyKHR(Device.GetHandle(), &WrappedCreateInfo, &VulkanPipelineKey) != VK_SUCCESS)
	{
		Pipeline = WrappedCreateGraphicsPipelines(CreateInfo, ShaderView);
		INC_DWORD_STAT(STAT_VulkanNumPSOs);
		return Pipeline;
	}
	const FPipelineKey PipelineKey(VulkanPipelineKey);

	Pipeline = FindPipeline(CacheType, CreateInfo, PipelineKey, MakeArrayView(&Shader,1));
	if (Pipeline != VK_NULL_HANDLE)
	{
		return Pipeline;
	}

	INC_DWORD_STAT(STAT_VulkanPipelineBinaryCacheMisses);

	FCache& Cache = Caches[(int32)CacheType];
	Pipeline = CreateAndCapture(Cache, PipelineKey, CreateInfo, Flags2CreateInfo, ShaderView);
	INC_DWORD_STAT(STAT_VulkanNumPSOs);
	return Pipeline;
}

template <typename TPipelineCreateInfo>
VkPipeline FVulkanPipelineBinaryCacheManager::CreateFromBinaries(const FCache& Cache, const FCacheEntry& Entry, TPipelineCreateInfo& CreateInfo, TArrayView<FVulkanShader*> ShaderRefs)
{
	const int32 BinaryCount = Entry.ReferencedBinaries.Num();

	TArray<VkPipelineBinaryKeyKHR, TInlineAllocator<8>> BinaryKeys;
	TArray<VkPipelineBinaryDataKHR, TInlineAllocator<8>> BinaryDatas;
	BinaryKeys.SetNum(BinaryCount);
	BinaryDatas.SetNum(BinaryCount);
	for (int32 BinaryIndex = 0; BinaryIndex < BinaryCount; ++BinaryIndex)
	{
		const TUniquePtr<FBinaryBlob>* FoundBlob = Cache.Binaries.Find(Entry.ReferencedBinaries[BinaryIndex]);
		if (!ensure(FoundBlob))
		{
			// A missing blob invalidates the entry, the caller removes and recaptures it
			return VK_NULL_HANDLE;
		}
		const FBinaryBlob& Blob = **FoundBlob;
		ZeroVulkanStruct(BinaryKeys[BinaryIndex], VK_STRUCTURE_TYPE_PIPELINE_BINARY_KEY_KHR);
		BinaryKeys[BinaryIndex].keySize = Blob.BinaryKey.KeySize;
		FMemory::Memcpy(BinaryKeys[BinaryIndex].key, Blob.BinaryKey.Key, Blob.BinaryKey.KeySize);
		BinaryDatas[BinaryIndex].dataSize = Blob.Data.Num();
		BinaryDatas[BinaryIndex].pData = const_cast<uint8*>(Blob.Data.GetData());
	}

	const VkPipelineBinaryKeysAndDataKHR KeysAndData = {
		.binaryCount = (uint32)BinaryCount,
		.pPipelineBinaryKeys = BinaryKeys.GetData(),
		.pPipelineBinaryData = BinaryDatas.GetData()
	};

	const VkPipelineBinaryCreateInfoKHR BinaryCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_CREATE_INFO_KHR,
		.pNext = nullptr,
		.pKeysAndDataInfo = &KeysAndData,
		.pipeline = VK_NULL_HANDLE,
		.pPipelineCreateInfo = nullptr
	};

	TArray<VkPipelineBinaryKHR, TInlineAllocator<8>> BinaryHandles;
	BinaryHandles.SetNumZeroed(BinaryCount);

	VkPipelineBinaryHandlesInfoKHR HandlesInfo = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_HANDLES_INFO_KHR,
		.pNext = nullptr,
		.pipelineBinaryCount = (uint32)BinaryCount,
		.pPipelineBinaries = BinaryHandles.GetData()
	};

	VkResult Result = VulkanRHI::vkCreatePipelineBinariesKHR(Device.GetHandle(), &BinaryCreateInfo, VULKAN_CPU_ALLOCATOR, &HandlesInfo);

	VkPipeline OutPipeline = VK_NULL_HANDLE;
	if (Result == VK_SUCCESS)
	{
		VkPipelineBinaryInfoKHR BinaryInfo = {
			.sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_INFO_KHR,
			.pNext = nullptr,
			.binaryCount = (uint32)BinaryCount,
			.pPipelineBinaries = BinaryHandles.GetData()
		};

		const void* OriginalPNext = CreateInfo.pNext;
		BinaryInfo.pNext = OriginalPNext;
		CreateInfo.pNext = &BinaryInfo;
		if constexpr (std::is_same_v<TPipelineCreateInfo, VkComputePipelineCreateInfo>)
		{
			Result = VulkanRHI::vkCreateComputePipelines(Device.GetHandle(), VK_NULL_HANDLE, 1, &CreateInfo, VULKAN_CPU_ALLOCATOR, &OutPipeline);
		}
		else
		{
			Result = VulkanRHI::vkCreateGraphicsPipelines(Device.GetHandle(), VK_NULL_HANDLE, 1, &CreateInfo, VULKAN_CPU_ALLOCATOR, &OutPipeline);
		}
		CreateInfo.pNext = OriginalPNext;
		if (Result != VK_SUCCESS)
		{
			UE_LOGF(LogVulkanRHI, Display, "FVulkanPipelineBinaryCacheManager: could not create pipeline from binaries");
		}
	}

	for (VkPipelineBinaryKHR BinaryHandle : BinaryHandles)
	{
		if (BinaryHandle != VK_NULL_HANDLE)
		{
			VulkanRHI::vkDestroyPipelineBinaryKHR(Device.GetHandle(), BinaryHandle, VULKAN_CPU_ALLOCATOR);
		}
	}

	return OutPipeline;
}

template <typename TPipelineCreateInfo>
VkPipeline FVulkanPipelineBinaryCacheManager::CreateAndCapture(FCache& Cache, const FPipelineKey& PipelineKey, TPipelineCreateInfo& CreateInfo, VkPipelineCreateFlags2CreateInfo& Flags2CreateInfo, TArrayView<FVulkanShader*> ShaderRefs)
{
	// The flags struct only lives for this creation, safe to modify in place.
	Flags2CreateInfo.flags |= VK_PIPELINE_CREATE_2_CAPTURE_DATA_BIT_KHR;

	VkPipeline OutPipeline = VK_NULL_HANDLE;
	if constexpr (std::is_same_v<TPipelineCreateInfo, VkComputePipelineCreateInfo>)
	{
		OutPipeline = WrappedCreateComputePipelines(CreateInfo, ShaderRefs);
	}
	else
	{
		OutPipeline = WrappedCreateGraphicsPipelines(CreateInfo, ShaderRefs);
	}

	// Before we return the pipeline, strip out its capture data
	ON_SCOPE_EXIT
	{
		if (OutPipeline)
		{
			const VkReleaseCapturedPipelineDataInfoKHR ReleaseInfo = {
				.sType = VK_STRUCTURE_TYPE_RELEASE_CAPTURED_PIPELINE_DATA_INFO_KHR,
				.pNext = nullptr,
				.pipeline = OutPipeline
			};
			VulkanRHI::vkReleaseCapturedPipelineDataKHR(Device.GetHandle(), &ReleaseInfo, VULKAN_CPU_ALLOCATOR);
		}
	};

	const VkPipelineBinaryCreateInfoKHR BinaryCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_CREATE_INFO_KHR,
		.pNext = nullptr,
		.pKeysAndDataInfo = nullptr,
		.pipeline = OutPipeline,
		.pPipelineCreateInfo = nullptr
	};

	VkPipelineBinaryHandlesInfoKHR HandlesInfo;
	ZeroVulkanStruct(HandlesInfo, VK_STRUCTURE_TYPE_PIPELINE_BINARY_HANDLES_INFO_KHR);

	TArray<VkPipelineBinaryKHR, TInlineAllocator<8>> BinaryHandles;
	if (VulkanRHI::vkCreatePipelineBinariesKHR(Device.GetHandle(), &BinaryCreateInfo, VULKAN_CPU_ALLOCATOR, &HandlesInfo) == VK_SUCCESS && (HandlesInfo.pipelineBinaryCount > 0))
	{
		BinaryHandles.SetNumZeroed(HandlesInfo.pipelineBinaryCount);
		HandlesInfo.pPipelineBinaries = BinaryHandles.GetData();
		if (VulkanRHI::vkCreatePipelineBinariesKHR(Device.GetHandle(), &BinaryCreateInfo, VULKAN_CPU_ALLOCATOR, &HandlesInfo) != VK_SUCCESS)
		{
			BinaryHandles.Reset();
		}
	}

	if (BinaryHandles.Num() == 0)
	{
		UE_LOGF(LogVulkanRHI, Verbose, "FVulkanPipelineBinaryCacheManager: no binaries captured for a %s pipeline", TCHAR_TO_ANSI(GVulkanPipelineBinaryCacheNames[(int32)(&Cache - Caches)]));
		return OutPipeline;
	}

	TArray<TUniquePtr<FBinaryBlob>, TInlineAllocator<8>> ExtractedBlobs;
	ExtractedBlobs.Reserve(BinaryHandles.Num());

	bool bExtracted = true;
	for (int32 BinaryIndex = 0; BinaryIndex < BinaryHandles.Num(); ++BinaryIndex)
	{
		TUniquePtr<FBinaryBlob> Blob = MakeUnique<FBinaryBlob>();

		const VkPipelineBinaryDataInfoKHR DataInfo = {
			.sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_DATA_INFO_KHR,
			.pNext = nullptr,
			.pipelineBinary = BinaryHandles[BinaryIndex]
		};

		VkPipelineBinaryKeyKHR BinaryKey;
		ZeroVulkanStruct(BinaryKey, VK_STRUCTURE_TYPE_PIPELINE_BINARY_KEY_KHR);

		size_t DataSize = 0;
		if (VulkanRHI::vkGetPipelineBinaryDataKHR(Device.GetHandle(), &DataInfo, &BinaryKey, &DataSize, nullptr) != VK_SUCCESS)
		{
			bExtracted = false;
			break;
		}
		Blob->Data.SetNumUninitialized(DataSize);
		if (VulkanRHI::vkGetPipelineBinaryDataKHR(Device.GetHandle(), &DataInfo, &BinaryKey, &DataSize, Blob->Data.GetData()) != VK_SUCCESS)
		{
			bExtracted = false;
			break;
		}
		Blob->BinaryKey = FPipelineKey(BinaryKey);
		ExtractedBlobs.Add(MoveTemp(Blob));
	}

	for (VkPipelineBinaryKHR BinaryHandle : BinaryHandles)
	{
		VulkanRHI::vkDestroyPipelineBinaryKHR(Device.GetHandle(), BinaryHandle, VULKAN_CPU_ALLOCATOR);
	}

	if (bExtracted)
	{
		const uint64 NowTicks = FDateTime::UtcNow().GetTicks();
		{
			FRWScopeLock WriteLock(Cache.Lock, SLT_Write);
			if (!Cache.Entries.Contains(PipelineKey))
			{
				TUniquePtr<FCacheEntry> Entry = MakeUnique<FCacheEntry>();
				Entry->LastUsedTicks = NowTicks;
				Entry->ReferencedBinaries.Reserve(ExtractedBlobs.Num());
				for (TUniquePtr<FBinaryBlob>& Blob : ExtractedBlobs)
				{
					const FPipelineKey BinaryKey = Blob->BinaryKey;
					Entry->ReferencedBinaries.Add(BinaryKey);
					if (TUniquePtr<FBinaryBlob>* ExistingBlob = Cache.Binaries.Find(BinaryKey))
					{
						// Duplicate of a blob another pipeline already stores, keep the shared copy
						++(*ExistingBlob)->NumReferences;
					}
					else
					{
						Blob->NumReferences = 1;
						TotalCacheSize += Blob->GetSize();
						Cache.Binaries.Add(BinaryKey, MoveTemp(Blob));
					}
				}
				Cache.Entries.Add(PipelineKey, MoveTemp(Entry));
				Cache.bDirty = true;
			}
		}

		if (TotalCacheSize > ((uint64)GVulkanPipelineBinaryCacheMaxSizeMB << 20))
		{
			EvictLeastRecentlyUsed();
		}
	}

	return OutPipeline;
}

void FVulkanPipelineBinaryCacheManager::EvictLeastRecentlyUsed()
{
	const uint64 Budget = (uint64)GVulkanPipelineBinaryCacheMaxSizeMB << 20;
	if (TotalCacheSize <= Budget)
	{
		return;
	}

	struct FEvictionCandidate
	{
		int32 CacheIndex;
		FPipelineKey PipelineKey;
		uint64 LastUsedTicks;
	};

	TArray<FEvictionCandidate> Candidates;
	for (int32 CacheIndex = 0; CacheIndex < (int32)EVulkanPipelineBinaryCacheType::Count; ++CacheIndex)
	{
		FRWScopeLock ReadLock(Caches[CacheIndex].Lock, SLT_ReadOnly);
		Candidates.Reserve(Candidates.Num() + Caches[CacheIndex].Entries.Num());
		for (const auto& Pair : Caches[CacheIndex].Entries)
		{
			Candidates.Add({ CacheIndex, Pair.Key, Pair.Value->LastUsedTicks.load(std::memory_order_relaxed) });
		}
	}

	Candidates.Sort([](const FEvictionCandidate& A, const FEvictionCandidate& B) { return A.LastUsedTicks < B.LastUsedTicks; });

	int32 EvictedCount = 0;
	for (const FEvictionCandidate& Candidate : Candidates)
	{
		if (TotalCacheSize <= Budget)
		{
			break;
		}

		FCache& Cache = Caches[Candidate.CacheIndex];
		FRWScopeLock WriteLock(Cache.Lock, SLT_Write);
		TUniquePtr<FCacheEntry> RemovedEntry;
		if (Cache.Entries.RemoveAndCopyValue(Candidate.PipelineKey, RemovedEntry))
		{
			ReleaseBinaryReferences(Cache, *RemovedEntry);
			Cache.bDirty = true;
			++EvictedCount;
			INC_DWORD_STAT(STAT_VulkanPipelineBinaryCacheEvictions);
		}
	}

	UE_LOGF(LogVulkanRHI, Display, "FVulkanPipelineBinaryCacheManager: evicted %d entries, cache size now %llu bytes", EvictedCount, TotalCacheSize.load());
}

// Drops one reference per binary used by the entry, freeing blobs that reach zero references.
// The cache's write lock must be held.
void FVulkanPipelineBinaryCacheManager::ReleaseBinaryReferences(FCache& Cache, const FCacheEntry& Entry)
{
	for (const FPipelineKey& BinaryKey : Entry.ReferencedBinaries)
	{
		TUniquePtr<FBinaryBlob>* FoundBlob = Cache.Binaries.Find(BinaryKey);
		if (ensure(FoundBlob && ((*FoundBlob)->NumReferences > 0)) && (--(*FoundBlob)->NumReferences == 0))
		{
			TotalCacheSize -= (*FoundBlob)->GetSize();
			Cache.Binaries.Remove(BinaryKey);
		}
	}
}


void FVulkanPipelineBinaryCacheManager::CreateVertexInputLibraries()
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

	VERIFYVULKANRESULT(VulkanRHI::vkCreateGraphicsPipelines(Device.GetHandle(), VK_NULL_HANDLE, 1, &GraphicsPipelineCreateInfo, VULKAN_CPU_ALLOCATOR, &VertexInputPipelineLibraryVS));
	INC_DWORD_STAT(STAT_VulkanNumPSOs);

	if (Device.GetOptionalExtensions().HasEXTMeshShader)
	{
		// Mesh shader is the same, but without the dynamic states (no topology, no vertex input)
		DynamicStateCreateInfo.dynamicStateCount = 0;
		DynamicStateCreateInfo.pDynamicStates = nullptr;

		VERIFYVULKANRESULT(VulkanRHI::vkCreateGraphicsPipelines(Device.GetHandle(), VK_NULL_HANDLE, 1, &GraphicsPipelineCreateInfo, VULKAN_CPU_ALLOCATOR, &VertexInputPipelineLibraryMS));
		INC_DWORD_STAT(STAT_VulkanNumPSOs);
	}
}

void FVulkanPipelineBinaryCacheManager::CreateEmptyFragmentStageLibrary()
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

	// Add the NullPS for platforms that don't allow a null pixel stage
	VkShaderModuleCreateInfo ModuleCreateInfo;
	VkPipelineShaderStageCreateInfo ShaderStageCreateInfo;
	TArrayView<uint32> SpirvCode;
	ANSICHAR EntryPoint[24];
	VkShaderDescriptorSetAndBindingMappingInfoEXT BindingMappingInfo;
	if (!FVulkanPlatform::SupportsNullPixelShader())
	{
		ZeroVulkanStruct(ModuleCreateInfo, VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
		ZeroVulkanStruct(ShaderStageCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);

		FVulkanPixelShader* PixelShader = ResourceCast(TShaderMapRef<FNULLPS>(GetGlobalShaderMap(GMaxRHIShaderPlatform)).GetPixelShader());

		SpirvCode = PixelShader->GetSpirvCode().GetCodeView();
		PixelShader->GetEntryPoint(EntryPoint, 24);

		ModuleCreateInfo = {
			.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
			.pNext = nullptr,
			.flags = 0,
			.codeSize = SpirvCode.Num() * sizeof(uint32),
			.pCode = SpirvCode.GetData()
		};

		ShaderStageCreateInfo = {
			.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
			.pNext = &ModuleCreateInfo,
			.flags = 0,
			.stage = VK_SHADER_STAGE_FRAGMENT_BIT,
			.module = VK_NULL_HANDLE,
			.pName = EntryPoint,
			.pSpecializationInfo = nullptr
		};

		GraphicsPipelineCreateInfo.pStages = &ShaderStageCreateInfo;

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
	}

	VERIFYVULKANRESULT(VulkanRHI::vkCreateGraphicsPipelines(Device.GetHandle(), VK_NULL_HANDLE, 1, &GraphicsPipelineCreateInfo, VULKAN_CPU_ALLOCATOR, &EmptyFragmentStageLibrary));
	INC_DWORD_STAT(STAT_VulkanNumPSOs);
}

VkPipeline FVulkanPipelineBinaryCacheManager::FindOrCreateFragmentOutputStateLibrary(const FVulkanGraphicsPipelineState& GraphicsPipelineState)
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

void FVulkanPipelineBinaryCacheManager::CreateSpecializedGraphicsPipelineLibrary(EVulkanPipelineBinaryCacheType CacheType, VkGraphicsPipelineCreateInfo& InCreateInfo, FVulkanShader* Shader)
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

VkPipeline FVulkanPipelineBinaryCacheManager::CreatePreRasterShaderLibrary(FVulkanShader* Shader, VkShaderStageFlagBits StageFlag)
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
		return CreateGraphicsPipelineLibrary(EVulkanPipelineBinaryCacheType::PreRasterShaders, GraphicsPipelineCreateInfo, Shader);
	}
	else
	{
		CreateSpecializedGraphicsPipelineLibrary(EVulkanPipelineBinaryCacheType::PreRasterShaders, GraphicsPipelineCreateInfo, Shader);
		return VK_NULL_HANDLE;
	}
}

VkPipeline FVulkanPipelineBinaryCacheManager::CreatePixelShaderLibrary(FVulkanShader* PixelShader)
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
		return CreateGraphicsPipelineLibrary(EVulkanPipelineBinaryCacheType::FragmentShader, GraphicsPipelineCreateInfo, PixelShader);
	}
	else
	{
		CreateSpecializedGraphicsPipelineLibrary(EVulkanPipelineBinaryCacheType::FragmentShader, GraphicsPipelineCreateInfo, PixelShader);
		return VK_NULL_HANDLE;
	}
}


extern bool GEnableGfxPipelineCrashContext;
VkPipeline FVulkanPipelineBinaryCacheManager::WrappedCreateGraphicsPipelines(VkGraphicsPipelineCreateInfo& CreateInfo, TArrayView<FVulkanShader*> Shaders)
{
#if WITH_ADDITIONAL_CRASH_CONTEXTS
	// during a crash write out the shader hashes and give the platform's pipeline crash handler an opportunity.
	const uint32 ThreadId = FPlatformTLS::GetCurrentThreadId();
	auto AddToCrash = [Shaders, ThreadId](FCrashContextExtendedWriter& Writer)
	{
		TCHAR ExtraString[64] = { 0 };
		FCString::Snprintf(ExtraString, UE_ARRAY_COUNT(ExtraString), TEXT("(tid:%u)"), ThreadId);
		FVulkanPlatform::OnCreatePipelineCrash(Writer, Shaders, ExtraString, false);
	};

	UE_ADD_CRASH_CONTEXT_SCOPE((GEnableGfxPipelineCrashContext ? MoveTemp(AddToCrash) : TUniqueFunction<void(FCrashContextExtendedWriter&)>([](FCrashContextExtendedWriter&) {})));
#endif

	VkPipeline OutPipeline = VK_NULL_HANDLE;
	VERIFYVULKANRESULT(VulkanRHI::vkCreateGraphicsPipelines(Device.GetHandle(), VK_NULL_HANDLE, 1, &CreateInfo, VULKAN_CPU_ALLOCATOR, &OutPipeline));
	return OutPipeline;
}

extern bool GEnableComputePipelineCrashContext;
VkPipeline FVulkanPipelineBinaryCacheManager::WrappedCreateComputePipelines(VkComputePipelineCreateInfo& CreateInfo, TArrayView<FVulkanShader*> Shaders)
{
#if WITH_ADDITIONAL_CRASH_CONTEXTS
	// during a crash write out the shader hashes and give the platform's pipeline crash handler an opportunity.
	const uint32 ThreadId = FPlatformTLS::GetCurrentThreadId();
	auto AddToCrash = [Shaders, ThreadId](FCrashContextExtendedWriter& Writer)
	{
		TCHAR ExtraString[64] = { 0 };
		FCString::Snprintf(ExtraString, UE_ARRAY_COUNT(ExtraString), TEXT("(tid:%u)"), ThreadId);
		FVulkanPlatform::OnCreatePipelineCrash(Writer, Shaders, ExtraString, false);
	};

	UE_ADD_CRASH_CONTEXT_SCOPE((GEnableComputePipelineCrashContext ? MoveTemp(AddToCrash) : TUniqueFunction<void(FCrashContextExtendedWriter&)>([](FCrashContextExtendedWriter&) {})));
#endif

	VkPipeline OutPipeline = VK_NULL_HANDLE;
	VERIFYVULKANRESULT(VulkanRHI::vkCreateComputePipelines(Device.GetHandle(), VK_NULL_HANDLE, 1, &CreateInfo, VULKAN_CPU_ALLOCATOR, &OutPipeline));
	return OutPipeline;
}


VkPipeline FVulkanPipelineBinaryCacheManager::LinkComputePipeline(FVulkanComputePipelineState& ComputePipelineState, VkComputePipelineCreateInfo& InCreateInfo)
{
	checkfSlow(!FindPNext<VkPipelineCreateFlags2CreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO, InCreateInfo.pNext),
		TEXT("VkPipelineCreateFlags2CreateInfo should not be added to pNext chain."));

	FVulkanShader* Shader = ResourceCast(ComputePipelineState.GetComputeShader());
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

	if (!IsCacheTypeEnabled(EVulkanPipelineBinaryCacheType::ComputePipeline))
	{
		return WrappedCreateComputePipelines(InCreateInfo, ShaderView);
	}

	// Key the lookup on the pristine create info, before any capture or binary structs are chained in.
	const VkPipelineCreateInfoKHR WrappedCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_CREATE_INFO_KHR,
		.pNext = &InCreateInfo
	};

	VkPipelineBinaryKeyKHR VulkanPipelineKey;
	ZeroVulkanStruct(VulkanPipelineKey, VK_STRUCTURE_TYPE_PIPELINE_BINARY_KEY_KHR);
	if (VulkanRHI::vkGetPipelineKeyKHR(Device.GetHandle(), &WrappedCreateInfo, &VulkanPipelineKey) != VK_SUCCESS)
	{
		return WrappedCreateComputePipelines(InCreateInfo, ShaderView);
	}
	const FPipelineKey PipelineKey(VulkanPipelineKey);

	VkPipeline Pipeline = FindPipeline(EVulkanPipelineBinaryCacheType::ComputePipeline, InCreateInfo, PipelineKey, ShaderView);
	if (Pipeline != VK_NULL_HANDLE)
	{
		return Pipeline;
	}

	INC_DWORD_STAT(STAT_VulkanPipelineBinaryCacheMisses);

	FCache& Cache = Caches[(int32)EVulkanPipelineBinaryCacheType::ComputePipeline];
	const VkPipeline ReturnHandle = CreateAndCapture(Cache, PipelineKey, InCreateInfo, Flags2CreateInfo, ShaderView);
	return ReturnHandle;
}
