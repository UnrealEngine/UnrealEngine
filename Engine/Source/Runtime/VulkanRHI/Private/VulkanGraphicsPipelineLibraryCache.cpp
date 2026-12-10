// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	VulkanGraphicsPipelineLibraryCache.cpp: disk caches of the graphics pipeline
	library code paths, declared in VulkanGraphicsPipelineLibrary.h. One is based
	on VK_KHR_pipeline_binary and the other one on VkPipelineCache.
=============================================================================*/

#include "VulkanGraphicsPipelineLibrary.h"
#include "VulkanRHIPrivate.h"
#include "VulkanDevice.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/ScopeTryLock.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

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

static int32 GVulkanPipelineCacheMaxSizeMB = 1024;
static FAutoConsoleVariableRef GVulkanPipelineCacheMaxSizeMBCVar(
	TEXT("r.Vulkan.GraphicPipelineLibrary.PipelineCache.MaxSizeMB"),
	GVulkanPipelineCacheMaxSizeMB,
	TEXT("Total size budget in MB across the VkPipelineCache files of the graphics pipeline library code paths.\n")
	TEXT("A VkPipelineCache can't evict entries: when the files exceed this budget at startup,\n")
	TEXT("they are all deleted and the caches start empty. (default: 1024)"),
	ECVF_ReadOnly
);

static int32 GVulkanPipelineCacheAutoSaveInterval = 60;
static FAutoConsoleVariableRef GVulkanPipelineCacheAutoSaveIntervalCVar(
	TEXT("r.Vulkan.GraphicPipelineLibrary.PipelineCache.AutoSaveIntervalSeconds"),
	GVulkanPipelineCacheAutoSaveInterval,
	TEXT("Minimum time in seconds between automatic saves of the VkPipelineCache objects that received pipelines.\n")
	TEXT("0 disables autosave, caches are then only saved on request (r.Vulkan.SavePipelineCache or -savevulkanpsocacheonexit). (default: 60)"),
	ECVF_ReadOnly
);

static int32 GVulkanPipelineCachePruneStaleFiles = 1;
static FAutoConsoleVariableRef GVulkanPipelineCachePruneStaleFilesCVar(
	TEXT("r.Vulkan.GraphicPipelineLibrary.PipelineCache.PruneStaleFiles"),
	GVulkanPipelineCachePruneStaleFiles,
	TEXT("Controls the deletion of stale VkPipelineCache files at startup.\n")
	TEXT("0: Never delete cache files\n")
	TEXT("1: Delete all cache files that do not match the current device and pipeline cache UUID (default)\n")
	TEXT("2: Only delete outdated cache files belonging to the current vendor/device id, keeping caches of other GPUs in the system"),
	ECVF_ReadOnly
);

DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Binary Cache Hits"), STAT_VulkanPipelineBinaryCacheHits, STATGROUP_VulkanGraphicPipelineLibs);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Binary Cache Misses"), STAT_VulkanPipelineBinaryCacheMisses, STATGROUP_VulkanGraphicPipelineLibs);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Binary Cache Evictions"), STAT_VulkanPipelineBinaryCacheEvictions, STATGROUP_VulkanGraphicPipelineLibs);

static constexpr uint32 GVulkanPipelineBinaryCacheMagic = 0x42504B56; // 'VKPB'
static constexpr uint32 GVulkanPipelineBinaryCacheVersion = 2;  // v2: binaries are stored deduplicated, entries reference them by key

FVulkanPipelineBinaryCacheManager::FVulkanPipelineBinaryCacheManager(FVulkanDevice& InDevice)
	: Device(InDevice)
	, CacheFolder(FPaths::ProjectSavedDir() / TEXT("RHICache") / GVulkanRHI->GetName())
{
	FMemory::Memzero(GlobalKey);
}

void FVulkanPipelineBinaryCacheManager::InitAndLoad(int32 InCacheMode)
{
	CacheMode = InCacheMode;

	// The graphics pipeline library code paths do not need VK_KHR_pipeline_binary, so it may be missing here
	bEnabled = (CacheMode != (int32)EVulkanPipelineCacheMode::Disabled) && Device.SupportsGraphicPipelineLibraries() && Device.GetOptionalExtensions().HasKHRPipelineBinary;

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
	GlobalKey = FVulkanPipelineBinaryKey(VulkanGlobalKey);
	UE_LOGF(LogVulkanRHI, Display, "FVulkanPipelineBinaryCacheManager: device global key is %ls", *BytesToHex(GlobalKey.Key, GlobalKey.KeySize));

	PruneStaleCacheFiles();

	for (int32 CacheTypeIndex = 0; CacheTypeIndex < (int32)EVulkanPipelineCacheType::Count; ++CacheTypeIndex)
	{
		if (IsCacheTypeEnabled((EVulkanPipelineCacheType)CacheTypeIndex))
		{
			LoadCacheFile((EVulkanPipelineCacheType)CacheTypeIndex);
		}
	}

	EvictLeastRecentlyUsed();

	LastSaveTime = FPlatformTime::Seconds();
}

bool FVulkanPipelineBinaryCacheManager::IsCacheTypeEnabled(EVulkanPipelineCacheType CacheType) const
{
	return bEnabled && IsVulkanPipelineCacheTypeInMode(CacheType, CacheMode);
}

FString FVulkanPipelineBinaryCacheManager::GetCacheFilename(EVulkanPipelineCacheType CacheType) const
{
	const VkPhysicalDeviceProperties& DeviceProperties = Device.GetDeviceProperties();
	return CacheFolder / FString::Printf(TEXT("%s.vkpb.%x.%x.%s"),
		LexToString(CacheType), DeviceProperties.vendorID, DeviceProperties.deviceID, *BytesToHex(GlobalKey.Key, GlobalKey.KeySize));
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
		for (int32 CacheTypeIndex = 0; CacheTypeIndex < (int32)EVulkanPipelineCacheType::Count; ++CacheTypeIndex)
		{
			const FString Prefix = LexToString((EVulkanPipelineCacheType)CacheTypeIndex) + PrefixSuffix;
			const FString ExpectedLeafName = FPaths::GetCleanFilename(GetCacheFilename((EVulkanPipelineCacheType)CacheTypeIndex));
			if (FoundFile.StartsWith(Prefix) && (FoundFile != ExpectedLeafName))
			{
				UE_LOGF(LogVulkanRHI, Display, "FVulkanPipelineBinaryCacheManager: deleting stale cache file '%ls'", *FoundFile);
				IFileManager::Get().Delete(*(CacheFolder / FoundFile));
				break;
			}
		}
	}
}

void FVulkanPipelineBinaryCacheManager::LoadCacheFile(EVulkanPipelineCacheType CacheType)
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

		const FVulkanPipelineBinaryKey BinaryKey = Blob->BinaryKey;
		FRWScopeLock WriteLock(Cache.Lock, SLT_Write);
		Cache.Binaries.Add(BinaryKey, MoveTemp(Blob));
	}

	for (uint32 EntryIndex = 0; EntryIndex < EntryCount; ++EntryIndex)
	{
		FVulkanPipelineBinaryKey PipelineKey;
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
		if (Ar.IsError() || ((uint64)ReferencedBinaryCount * sizeof(FVulkanPipelineBinaryKey::KeySize) > (uint64)FileData.Num()))
		{
			DiscardCache();
			return;
		}

		TUniquePtr<FCacheEntry> Entry = MakeUnique<FCacheEntry>();
		Entry->LastUsedTicks = LastUsedTicks;
		Entry->ReferencedBinaries.SetNum(ReferencedBinaryCount);
		for (FVulkanPipelineBinaryKey& BinaryKey : Entry->ReferencedBinaries)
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
			for (const FVulkanPipelineBinaryKey& BinaryKey : Entry->ReferencedBinaries)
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

void FVulkanPipelineBinaryCacheManager::SaveCacheFile(EVulkanPipelineCacheType CacheType)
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
			FVulkanPipelineBinaryKey PipelineKey = Pair.Key;
			uint64 LastUsedTicks = Pair.Value->LastUsedTicks.load(std::memory_order_relaxed);
			uint32 ReferencedBinaryCount = Pair.Value->ReferencedBinaries.Num();
			Ar << PipelineKey.KeySize;
			Ar.Serialize(PipelineKey.Key, PipelineKey.KeySize);
			Ar << LastUsedTicks << ReferencedBinaryCount;
			for (FVulkanPipelineBinaryKey& BinaryKey : Pair.Value->ReferencedBinaries)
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

	for (int32 CacheTypeIndex = 0; CacheTypeIndex < (int32)EVulkanPipelineCacheType::Count; ++CacheTypeIndex)
	{
		if (Caches[CacheTypeIndex].bDirty)
		{
			SaveCacheFile((EVulkanPipelineCacheType)CacheTypeIndex);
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

bool FVulkanPipelineBinaryCacheManager::GetPipelineKeyInternal(const void* PipelineCreateInfo, FVulkanPipelineBinaryKey& OutPipelineKey) const
{
	const VkPipelineCreateInfoKHR WrappedCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_CREATE_INFO_KHR,
		.pNext = const_cast<void*>(PipelineCreateInfo)
	};

	VkPipelineBinaryKeyKHR VulkanPipelineKey;
	ZeroVulkanStruct(VulkanPipelineKey, VK_STRUCTURE_TYPE_PIPELINE_BINARY_KEY_KHR);
	if (VulkanRHI::vkGetPipelineKeyKHR(Device.GetHandle(), &WrappedCreateInfo, &VulkanPipelineKey) != VK_SUCCESS)
	{
		return false;
	}

	OutPipelineKey = FVulkanPipelineBinaryKey(VulkanPipelineKey);
	return true;
}

bool FVulkanPipelineBinaryCacheManager::GetPipelineKey(const VkGraphicsPipelineCreateInfo& CreateInfo, FVulkanPipelineBinaryKey& OutPipelineKey) const
{
	return GetPipelineKeyInternal(&CreateInfo, OutPipelineKey);
}

bool FVulkanPipelineBinaryCacheManager::GetPipelineKey(const VkComputePipelineCreateInfo& CreateInfo, FVulkanPipelineBinaryKey& OutPipelineKey) const
{
	return GetPipelineKeyInternal(&CreateInfo, OutPipelineKey);
}

template <typename TPipelineCreateInfo>
VkPipeline FVulkanPipelineBinaryCacheManager::FindPipelineInternal(EVulkanPipelineCacheType CacheType, TPipelineCreateInfo& CreateInfo, const FVulkanPipelineBinaryKey& PipelineKey)
{
	FCache& Cache = Caches[(int32)CacheType];

	bool bInvalidEntry = false;
	{
		// The read lock is held across the pipeline creation so eviction can't free the blobs the driver reads.
		FRWScopeLock ReadLock(Cache.Lock, SLT_ReadOnly);
		if (const TUniquePtr<FCacheEntry>* FoundEntry = Cache.Entries.Find(PipelineKey))
		{
			// Not verified on purpose: rejected binaries fall back to a recapture below
			const VkPipeline Pipeline = CreateFromBinaries(Cache, **FoundEntry, CreateInfo);
			if (Pipeline != VK_NULL_HANDLE)
			{
				(*FoundEntry)->LastUsedTicks.store(FDateTime::UtcNow().GetTicks(), std::memory_order_relaxed);
				INC_DWORD_STAT(STAT_VulkanPipelineBinaryCacheHits);
				return Pipeline;
			}
			bInvalidEntry = true;
		}
	}

	if (bInvalidEntry)
	{
		UE_LOGF(LogVulkanRHI, Verbose, "FVulkanPipelineBinaryCacheManager: stored binaries were rejected, recapturing %ls entry", LexToString(CacheType));
		FRWScopeLock WriteLock(Cache.Lock, SLT_Write);
		TUniquePtr<FCacheEntry> RemovedEntry;
		if (Cache.Entries.RemoveAndCopyValue(PipelineKey, RemovedEntry))
		{
			ReleaseBinaryReferences(Cache, *RemovedEntry);
			Cache.bDirty = true;
		}
	}

	INC_DWORD_STAT(STAT_VulkanPipelineBinaryCacheMisses);
	return VK_NULL_HANDLE;
}

VkPipeline FVulkanPipelineBinaryCacheManager::FindPipeline(EVulkanPipelineCacheType CacheType, VkGraphicsPipelineCreateInfo& CreateInfo, const FVulkanPipelineBinaryKey& PipelineKey)
{
	return FindPipelineInternal(CacheType, CreateInfo, PipelineKey);
}

VkPipeline FVulkanPipelineBinaryCacheManager::FindPipeline(EVulkanPipelineCacheType CacheType, VkComputePipelineCreateInfo& CreateInfo, const FVulkanPipelineBinaryKey& PipelineKey)
{
	return FindPipelineInternal(CacheType, CreateInfo, PipelineKey);
}

template <typename TPipelineCreateInfo>
VkPipeline FVulkanPipelineBinaryCacheManager::CreateFromBinaries(const FCache& Cache, const FCacheEntry& Entry, TPipelineCreateInfo& CreateInfo)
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

void FVulkanPipelineBinaryCacheManager::CapturePipelineBinaries(EVulkanPipelineCacheType CacheType, const FVulkanPipelineBinaryKey& PipelineKey, VkPipeline Pipeline)
{
	FCache& Cache = Caches[(int32)CacheType];

	// Before we return, strip the capture data out of the pipeline
	ON_SCOPE_EXIT
	{
		const VkReleaseCapturedPipelineDataInfoKHR ReleaseInfo = {
			.sType = VK_STRUCTURE_TYPE_RELEASE_CAPTURED_PIPELINE_DATA_INFO_KHR,
			.pNext = nullptr,
			.pipeline = Pipeline
		};
		VulkanRHI::vkReleaseCapturedPipelineDataKHR(Device.GetHandle(), &ReleaseInfo, VULKAN_CPU_ALLOCATOR);
	};

	const VkPipelineBinaryCreateInfoKHR BinaryCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_CREATE_INFO_KHR,
		.pNext = nullptr,
		.pKeysAndDataInfo = nullptr,
		.pipeline = Pipeline,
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
		UE_LOGF(LogVulkanRHI, Verbose, "FVulkanPipelineBinaryCacheManager: no binaries captured for a %ls pipeline", LexToString(CacheType));
		return;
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
		Blob->BinaryKey = FVulkanPipelineBinaryKey(BinaryKey);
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
					const FVulkanPipelineBinaryKey BinaryKey = Blob->BinaryKey;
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
		FVulkanPipelineBinaryKey PipelineKey;
		uint64 LastUsedTicks;
	};

	TArray<FEvictionCandidate> Candidates;
	for (int32 CacheIndex = 0; CacheIndex < (int32)EVulkanPipelineCacheType::Count; ++CacheIndex)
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
	for (const FVulkanPipelineBinaryKey& BinaryKey : Entry.ReferencedBinaries)
	{
		TUniquePtr<FBinaryBlob>* FoundBlob = Cache.Binaries.Find(BinaryKey);
		if (ensure(FoundBlob && ((*FoundBlob)->NumReferences > 0)) && (--(*FoundBlob)->NumReferences == 0))
		{
			TotalCacheSize -= (*FoundBlob)->GetSize();
			Cache.Binaries.Remove(BinaryKey);
		}
	}
}

FVulkanPipelineCacheManager::FVulkanPipelineCacheManager(FVulkanDevice& InDevice)
	: Device(InDevice)
	, CacheFolder(FPaths::ProjectSavedDir() / TEXT("RHICache") / GVulkanRHI->GetName())
{
}

FVulkanPipelineCacheManager::~FVulkanPipelineCacheManager()
{
	if (AutoSaveTask.IsValid() && !AutoSaveTask->IsComplete())
	{
		AutoSaveTask->Wait();
	}

	for (FCache& Cache : Caches)
	{
		if (Cache.Handle != VK_NULL_HANDLE)
		{
			VulkanRHI::vkDestroyPipelineCache(Device.GetHandle(), Cache.Handle, VULKAN_CPU_ALLOCATOR);
			Cache.Handle = VK_NULL_HANDLE;
		}
	}
}

void FVulkanPipelineCacheManager::InitAndLoad(int32 CacheMode)
{
	if ((CacheMode == (int32)EVulkanPipelineCacheMode::Disabled) || !Device.SupportsGraphicPipelineLibraries())
	{
		return;
	}

	PruneStaleCacheFiles();

	uint32 EnabledCacheTypes = 0;
	for (int32 CacheTypeIndex = 0; CacheTypeIndex < (int32)EVulkanPipelineCacheType::Count; ++CacheTypeIndex)
	{
		if (IsVulkanPipelineCacheTypeInMode((EVulkanPipelineCacheType)CacheTypeIndex, CacheMode))
		{
			EnabledCacheTypes |= (1u << CacheTypeIndex);
		}
	}

	DiscardCacheFilesOverBudget(EnabledCacheTypes);

	for (int32 CacheTypeIndex = 0; CacheTypeIndex < (int32)EVulkanPipelineCacheType::Count; ++CacheTypeIndex)
	{
		if ((EnabledCacheTypes & (1u << CacheTypeIndex)) != 0)
		{
			LoadCacheFile((EVulkanPipelineCacheType)CacheTypeIndex);
			bEnabled |= IsCacheTypeEnabled((EVulkanPipelineCacheType)CacheTypeIndex);
		}
	}

	LastSaveTime = FPlatformTime::Seconds();
}

void FVulkanPipelineCacheManager::OnPipelineCreated(EVulkanPipelineCacheType CacheType)
{
	FCache& Cache = Caches[(int32)CacheType];
	if ((Cache.Handle != VK_NULL_HANDLE) && !Cache.bDirty.load(std::memory_order_relaxed))
	{
		Cache.bDirty.store(true, std::memory_order_relaxed);
	}
}

FString FVulkanPipelineCacheManager::GetCacheFilename(EVulkanPipelineCacheType CacheType) const
{
	// Same identification as the header of the pipeline cache data, the driver refuses data from another device or version
	const VkPhysicalDeviceProperties& DeviceProperties = Device.GetDeviceProperties();
	return CacheFolder / FString::Printf(TEXT("%s.vkpc.%x.%x.%s"),
		LexToString(CacheType), DeviceProperties.vendorID, DeviceProperties.deviceID, *BytesToHex(DeviceProperties.pipelineCacheUUID, VK_UUID_SIZE));
}

void FVulkanPipelineCacheManager::PruneStaleCacheFiles()
{
	if (GVulkanPipelineCachePruneStaleFiles == 0)
	{
		return;
	}

	// In device-only mode the prefix includes the vendor/device id, so caches created by
	// other GPUs in the system survive a GPU switch.
	const VkPhysicalDeviceProperties& DeviceProperties = Device.GetDeviceProperties();
	const FString PrefixSuffix = (GVulkanPipelineCachePruneStaleFiles == 2)
		? FString::Printf(TEXT(".vkpc.%x.%x."), DeviceProperties.vendorID, DeviceProperties.deviceID)
		: FString(TEXT(".vkpc."));

	TArray<FString> FoundFiles;
	IFileManager::Get().FindFiles(FoundFiles, *(CacheFolder / TEXT("*.vkpc.*")), true, false);

	for (const FString& FoundFile : FoundFiles)
	{
		for (int32 CacheTypeIndex = 0; CacheTypeIndex < (int32)EVulkanPipelineCacheType::Count; ++CacheTypeIndex)
		{
			const EVulkanPipelineCacheType CacheType = (EVulkanPipelineCacheType)CacheTypeIndex;
			const FString Prefix = LexToString(CacheType) + PrefixSuffix;
			const FString ExpectedLeafName = FPaths::GetCleanFilename(GetCacheFilename(CacheType));
			if (FoundFile.StartsWith(Prefix) && (FoundFile != ExpectedLeafName))
			{
				UE_LOGF(LogVulkanRHI, Display, "FVulkanPipelineCacheManager: deleting stale cache file '%ls'", *FoundFile);
				IFileManager::Get().Delete(*(CacheFolder / FoundFile));
				break;
			}
		}
	}
}

void FVulkanPipelineCacheManager::DiscardCacheFilesOverBudget(uint32 EnabledCacheTypes)
{
	int64 TotalFileSize = 0;
	for (int32 CacheTypeIndex = 0; CacheTypeIndex < (int32)EVulkanPipelineCacheType::Count; ++CacheTypeIndex)
	{
		if ((EnabledCacheTypes & (1u << CacheTypeIndex)) != 0)
		{
			// FileSize returns INDEX_NONE for a missing file
			TotalFileSize += FMath::Max<int64>(IFileManager::Get().FileSize(*GetCacheFilename((EVulkanPipelineCacheType)CacheTypeIndex)), 0);
		}
	}

	if (TotalFileSize <= ((int64)GVulkanPipelineCacheMaxSizeMB << 20))
	{
		return;
	}

	UE_LOGF(LogVulkanRHI, Display, "FVulkanPipelineCacheManager: cache files use %.2f MiB which is over the budget of %d MiB, deleting them to start from empty caches",
		(float)TotalFileSize / (1024.0f * 1024.0f), GVulkanPipelineCacheMaxSizeMB);

	for (int32 CacheTypeIndex = 0; CacheTypeIndex < (int32)EVulkanPipelineCacheType::Count; ++CacheTypeIndex)
	{
		if ((EnabledCacheTypes & (1u << CacheTypeIndex)) != 0)
		{
			IFileManager::Get().Delete(*GetCacheFilename((EVulkanPipelineCacheType)CacheTypeIndex));
		}
	}
}

void FVulkanPipelineCacheManager::LoadCacheFile(EVulkanPipelineCacheType CacheType)
{
	FCache& Cache = Caches[(int32)CacheType];
	const FString Filename = GetCacheFilename(CacheType);
	const double StartTime = FPlatformTime::Seconds();

	TArray<uint8> FileData;
	if (FFileHelper::LoadFileToArray(FileData, *Filename, FILEREAD_Silent) && !FVulkanPlatform::PSOBinaryCacheMatches(&Device, FileData))
	{
		UE_LOGF(LogVulkanRHI, Warning, "FVulkanPipelineCacheManager: discarding cache file '%ls', its header does not match the device", *Filename);
		FileData.Empty();
	}

	VkPipelineCacheCreateInfo PipelineCacheCreateInfo;
	ZeroVulkanStruct(PipelineCacheCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO);
	PipelineCacheCreateInfo.initialDataSize = FileData.Num();
	PipelineCacheCreateInfo.pInitialData = FileData.GetData();

	VkResult Result = VulkanRHI::vkCreatePipelineCache(Device.GetHandle(), &PipelineCacheCreateInfo, VULKAN_CPU_ALLOCATOR, &Cache.Handle);
	if ((Result != VK_SUCCESS) && (FileData.Num() > 0))
	{
		UE_LOGF(LogVulkanRHI, Warning, "FVulkanPipelineCacheManager: the driver rejected cache file '%ls' (VkResult=%d), starting from an empty cache", *Filename, (int32)Result);
		FileData.Empty();
		PipelineCacheCreateInfo.initialDataSize = 0;
		PipelineCacheCreateInfo.pInitialData = nullptr;
		Cache.Handle = VK_NULL_HANDLE;
		Result = VulkanRHI::vkCreatePipelineCache(Device.GetHandle(), &PipelineCacheCreateInfo, VULKAN_CPU_ALLOCATOR, &Cache.Handle);
	}

	if (Result != VK_SUCCESS)
	{
		UE_LOGF(LogVulkanRHI, Warning, "FVulkanPipelineCacheManager: failed to create the %ls pipeline cache (VkResult=%d), these pipelines will not be cached", LexToString(CacheType), (int32)Result);
		Cache.Handle = VK_NULL_HANDLE;
		return;
	}

	// Taken from the driver rather than from the file: an empty cache already has a header, and the driver can drop entries it can't use
	size_t DataSize = 0;
	if (VulkanRHI::vkGetPipelineCacheData(Device.GetHandle(), Cache.Handle, &DataSize, nullptr) == VK_SUCCESS)
	{
		Cache.SavedDataSize = DataSize;
	}

	if (FileData.Num() > 0)
	{
		UE_LOGF(LogVulkanRHI, Display, "FVulkanPipelineCacheManager: loaded '%ls' (%.2f MiB) in %.3f seconds",
			*Filename, (float)FileData.Num() / (1024.0f * 1024.0f), (float)(FPlatformTime::Seconds() - StartTime));
	}
}

void FVulkanPipelineCacheManager::SaveCacheFile(EVulkanPipelineCacheType CacheType)
{
	FCache& Cache = Caches[(int32)CacheType];

	// Cleared before retrieving the data: pipelines created in the meantime will re-mark it.
	Cache.bDirty = false;

	size_t DataSize = 0;
	VkResult Result = VulkanRHI::vkGetPipelineCacheData(Device.GetHandle(), Cache.Handle, &DataSize, nullptr);
	if (Result != VK_SUCCESS)
	{
		UE_LOGF(LogVulkanRHI, Warning, "FVulkanPipelineCacheManager: failed to query the size of the %ls pipeline cache (VkResult=%d)", LexToString(CacheType), (int32)Result);
		return;
	}

	// The cache only grows, an unchanged size means the pipelines created since the last save were all already in it
	if ((uint64)DataSize == Cache.SavedDataSize)
	{
		return;
	}

	if (DataSize > (size_t)MAX_int32)
	{
		UE_LOGF(LogVulkanRHI, Warning, "FVulkanPipelineCacheManager: the %ls pipeline cache is too large to be saved (%llu bytes)", LexToString(CacheType), (uint64)DataSize);
		return;
	}

	TArray<uint8> FileData;
	FileData.SetNumUninitialized((int32)DataSize);
	Result = VulkanRHI::vkGetPipelineCacheData(Device.GetHandle(), Cache.Handle, &DataSize, FileData.GetData());
	if (Result == VK_INCOMPLETE)
	{
		// Pipelines were added between the two calls. What was retrieved is a valid cache, the next save writes the rest.
		Cache.bDirty = true;
	}
	else if (Result != VK_SUCCESS)
	{
		UE_LOGF(LogVulkanRHI, Warning, "FVulkanPipelineCacheManager: failed to retrieve the data of the %ls pipeline cache (VkResult=%d)", LexToString(CacheType), (int32)Result);
		return;
	}
	FileData.SetNum((int32)DataSize, EAllowShrinking::No);

	const FString Filename = GetCacheFilename(CacheType);
	const FString TempFilename = Filename + TEXT(".tmp");
	if (FFileHelper::SaveArrayToFile(FileData, *TempFilename) && IFileManager::Get().Move(*Filename, *TempFilename))
	{
		Cache.SavedDataSize = DataSize;
		UE_LOGF(LogVulkanRHI, Display, "FVulkanPipelineCacheManager: saved '%ls' (%.2f MiB)", *Filename, (float)FileData.Num() / (1024.0f * 1024.0f));
	}
	else
	{
		UE_LOGF(LogVulkanRHI, Error, "FVulkanPipelineCacheManager: failed to save cache file '%ls'", *Filename);
		Cache.bDirty = true;
	}
}

void FVulkanPipelineCacheManager::SaveDirtyCaches()
{
	for (int32 CacheTypeIndex = 0; CacheTypeIndex < (int32)EVulkanPipelineCacheType::Count; ++CacheTypeIndex)
	{
		if (Caches[CacheTypeIndex].bDirty.load(std::memory_order_relaxed))
		{
			SaveCacheFile((EVulkanPipelineCacheType)CacheTypeIndex);
		}
	}
}

void FVulkanPipelineCacheManager::Save()
{
	if (!bEnabled)
	{
		return;
	}

	FScopeLock Lock(&SaveCS);

	// The autosave task could be writing one of the files we are about to write
	if (AutoSaveTask.IsValid() && !AutoSaveTask->IsComplete())
	{
		AutoSaveTask->Wait();
	}

	SaveDirtyCaches();

	LastSaveTime = FPlatformTime::Seconds();
}

void FVulkanPipelineCacheManager::Tick()
{
	if (!bEnabled || (GVulkanPipelineCacheAutoSaveInterval <= 0))
	{
		return;
	}

	// Skip the tick rather than stall the RHI thread while a synchronous Save() is running
	FScopeTryLock TryLock(&SaveCS);
	if (!TryLock.IsLocked())
	{
		return;
	}

	if (AutoSaveTask.IsValid() && !AutoSaveTask->IsComplete())
	{
		return;
	}

	if ((FPlatformTime::Seconds() - LastSaveTime) < (double)GVulkanPipelineCacheAutoSaveInterval)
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
		// Retrieving the data of a large cache and writing it takes too long for the RHI thread
		AutoSaveTask = FFunctionGraphTask::CreateAndDispatchWhenReady(
			[this]()
			{
				SaveDirtyCaches();
			}, TStatId(), nullptr, ENamedThreads::AnyBackgroundThreadNormalTask);

		LastSaveTime = FPlatformTime::Seconds();
	}
}
