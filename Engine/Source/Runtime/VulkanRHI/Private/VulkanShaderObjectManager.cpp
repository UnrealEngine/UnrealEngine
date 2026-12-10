// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VulkanRHIPrivate.h"
#include "VulkanShaderObjectManager.h"
#include "VulkanResources.h"
#include "VulkanDevice.h"
#include "VulkanPipeline.h"
#include "VulkanBindlessDescriptorManager.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/ScopeTryLock.h"
#include "RHIStrings.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"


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

static int32 GVulkanShaderObjectLinkedShadersOnly = 0;
static FAutoConsoleVariableRef CVarVulkanShaderObjectLinkedShadersOnly(
	TEXT("r.Vulkan.ShaderObject.LinkedShadersOnly"),
	GVulkanShaderObjectLinkedShadersOnly,
	TEXT("For debugging purposes only, causes severe hitches. Graphics pipelines only ever bind linked shader objects, never individual shader objects.\n")
	TEXT("Binding a pipeline whose linked shader objects are not ready queues their creation (even when r.Vulkan.ShaderObject.LinkedShaders is 0)\n")
	TEXT("and blocks until they are available. Helps isolate issues specific to individual or linked shader objects. (default: 0)"),
	ECVF_RenderThreadSafe
);

static int32 GVulkanShaderObjectCacheMode = (int32)EVulkanShaderObjectCacheMode::IndividualOnly;
static FAutoConsoleVariableRef CVarVulkanShaderObjectCacheMode(
	TEXT("r.Vulkan.ShaderObject.BinaryCache.Mode"),
	GVulkanShaderObjectCacheMode,
	TEXT("Selects which shader object binaries get cached to disk.\n")
	TEXT("0: Disabled, nothing is cached\n")
	TEXT("1: Cache everything: individual shader objects and the stages of linked shader object groups\n")
	TEXT("2: Cache individual shader objects only (default)\n")
	TEXT("3: Cache the stages of linked shader object groups only"),
	ECVF_ReadOnly
);

static int32 GVulkanShaderObjectCacheMaxSizeMB = 1024;
static FAutoConsoleVariableRef CVarVulkanShaderObjectCacheMaxSizeMB(
	TEXT("r.Vulkan.ShaderObject.BinaryCache.MaxSizeMB"),
	GVulkanShaderObjectCacheMaxSizeMB,
	TEXT("Total size budget in MB across all shader object binary caches. Least recently used entries\n")
	TEXT("are evicted when the total exceeds this budget. (default: 1024)"),
	ECVF_ReadOnly
);

static int32 GVulkanShaderObjectCacheAutoSaveInterval = 10;
static FAutoConsoleVariableRef CVarVulkanShaderObjectCacheAutoSaveInterval(
	TEXT("r.Vulkan.ShaderObject.BinaryCache.AutoSaveIntervalSeconds"),
	GVulkanShaderObjectCacheAutoSaveInterval,
	TEXT("Time in seconds between automatic saves of dirty shader object binary caches. Each autosave writes a single cache file\n")
	TEXT("from a background task, rotating through the dirty caches.\n")
	TEXT("0 disables autosave, caches are then only saved with the pipeline caches. (default: 60)"),
	ECVF_ReadOnly
);

static int32 GVulkanShaderObjectCacheShardBits = 5;
static FAutoConsoleVariableRef CVarVulkanShaderObjectCacheShardBits(
	TEXT("r.Vulkan.ShaderObject.BinaryCache.ShardBits"),
	GVulkanShaderObjectCacheShardBits,
	TEXT("Splits each shader object binary cache into 2^N shards backed by their own file, so saves only rewrite the shards that changed.\n")
	TEXT("Cache files written with a different value are not loaded. 0 disables sharding, clamped to 8. (default: 5)"),
	ECVF_ReadOnly
);

static int32 GVulkanShaderObjectCachePruneStaleFiles = 1;
static FAutoConsoleVariableRef CVarVulkanShaderObjectCachePruneStaleFiles(
	TEXT("r.Vulkan.ShaderObject.BinaryCache.PruneStaleFiles"),
	GVulkanShaderObjectCachePruneStaleFiles,
	TEXT("Controls the deletion of stale shader object binary cache files at startup.\n")
	TEXT("0: Never delete cache files\n")
	TEXT("1: Delete all cache files that do not match the current device and binary compatibility key (default)\n")
	TEXT("2: Only delete outdated cache files belonging to the current vendor/device id, keeping caches of other GPUs in the system"),
	ECVF_ReadOnly
);

static int32 GVulkanShaderObjectFreeComputeSource = 1;
static FAutoConsoleVariableRef CVarVulkanShaderObjectFreeComputeSource(
	TEXT("r.Vulkan.ShaderObject.FreeComputeSource"),
	GVulkanShaderObjectFreeComputeSource,
	TEXT("Free the SPIRV from compute shaders after the shader object is created (ignored when GPU crash debugging is enabled)."),
	ECVF_ReadOnly
);


DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("ShaderObject Cache Hits"), STAT_VulkanShaderObjectCacheHits, STATGROUP_VulkanPSO);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("ShaderObject Cache Misses"), STAT_VulkanShaderObjectCacheMisses, STATGROUP_VulkanPSO);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("ShaderObject Cache Evictions"), STAT_VulkanShaderObjectCacheEvictions, STATGROUP_VulkanPSO);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("ShaderObject Linking Tasks In Flight"), STAT_VulkanShaderObjectLinkingTasksInFlight, STATGROUP_VulkanPSO);


#define VKSO_ENABLE_DETAILED_STATS 1
#if VKSO_ENABLE_DETAILED_STATS
	#define VKSO_SCOPED_NAMED_EVENT_TEXT(Name) SCOPED_NAMED_EVENT_TEXT(Name, FColor::Orange)
#else
	#define VKSO_SCOPED_NAMED_EVENT_TEXT(Name)
#endif


static const TCHAR* GVulkanShaderObjectCacheNames[] =
{
	TEXT("Individual"),
	TEXT("Linked")
};
static_assert(UE_ARRAY_COUNT(GVulkanShaderObjectCacheNames) == FVulkanShaderObjectManager::NumCachedTypes, "Cache name table out of sync with EVulkanShaderObjectCacheType!");

static constexpr uint32 GVulkanShaderObjectCacheMagic = 0x4F534B56; // 'VKSO'
static constexpr uint32 GVulkanShaderObjectCacheVersion = 1;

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

bool FVulkanShaderObjectManager::UseLinkedShadersOnly() const
{
	return (GVulkanShaderObjectLinkedShadersOnly != 0);
}


FVulkanShaderObjectManager::FVulkanShaderObjectManager(FVulkanDevice& InDevice)
	: Device(InDevice)
	, NumShards(1 << FMath::Clamp(GVulkanShaderObjectCacheShardBits, 0, 8))
	, CacheFolder(FPaths::ProjectSavedDir() / TEXT("RHICache") / GVulkanRHI->GetName())
{
	for (int32 FrequencyIndex = 0; FrequencyIndex < NumCachedFrequencies; ++FrequencyIndex)
	{
		for (int32 CacheTypeIndex = 0; CacheTypeIndex < NumCachedTypes; ++CacheTypeIndex)
		{
			Caches[FrequencyIndex][CacheTypeIndex].SetNum(NumShards);
		}
	}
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

	if (AutoSaveTask.IsValid() && !AutoSaveTask->IsComplete())
	{
		AutoSaveTask->Wait();
	}
}

void FVulkanShaderObjectManager::InitAndLoad()
{
	bCacheEnabled = (GVulkanShaderObjectCacheMode != 0) && Device.SupportsShaderObjects();
	if (!bCacheEnabled)
	{
		return;
	}

	// The driver's binary UUID and version validate that stored binaries are still loadable on this device, the
	// context hash covers engine config that alters creation flags baked into binaries without being part of the UUID.
	const VkPhysicalDeviceShaderObjectPropertiesEXT& ShaderObjectProperties = Device.GetOptionalExtensionProperties().ShaderObjectProperties;
	uint32 ContextHash = Device.GetBindlessDescriptorManager()->UseDescriptorHeaps() ? 1 : 0;
	if (GRHISupportsAttachmentVariableRateShading)
	{
		ContextHash = HashCombine(ContextHash, (uint32)(GRHIVariableRateShadingImageDataType + 1));
	}
	if (Device.GetOptionalExtensions().HasEXTDeviceGeneratedCommands)
	{
		ContextHash = HashCombine(ContextHash, (uint32)VK_SHADER_CREATE_INDIRECT_BINDABLE_BIT_EXT);
	}
	BinaryCompatibilitySuffix = FString::Printf(TEXT("%s.%08x.%08x"),
		*BytesToHex(ShaderObjectProperties.shaderBinaryUUID, VK_UUID_SIZE), ShaderObjectProperties.shaderBinaryVersion, ContextHash);
	UE_LOGF(LogVulkanRHI, Display, "FVulkanShaderObjectManager: binary compatibility key is %ls", *BinaryCompatibilitySuffix);

	PruneStaleCacheFiles();

	ForEachCache([this](EShaderFrequency Frequency, EVulkanShaderObjectCacheType CacheType, int32 ShardIndex, FCache& Cache)
	{
		if (IsCacheTypeEnabled(CacheType))
		{
			LoadCacheFile(Frequency, CacheType, ShardIndex);
		}
	});

	EvictLeastRecentlyUsed();

	LastSaveTime = FPlatformTime::Seconds();
}

bool FVulkanShaderObjectManager::IsCacheTypeEnabled(EVulkanShaderObjectCacheType CacheType) const
{
	if (!bCacheEnabled)
	{
		return false;
	}

	if (CacheType == EVulkanShaderObjectCacheType::Linked)
	{
		return (GVulkanShaderObjectCacheMode == (int32)EVulkanShaderObjectCacheMode::CacheAll) || (GVulkanShaderObjectCacheMode == (int32)EVulkanShaderObjectCacheMode::LinkedOnly);
	}
	return (GVulkanShaderObjectCacheMode == (int32)EVulkanShaderObjectCacheMode::CacheAll) || (GVulkanShaderObjectCacheMode == (int32)EVulkanShaderObjectCacheMode::IndividualOnly);
}

int32 FVulkanShaderObjectManager::GetShardIndex(EShaderFrequency Frequency, EVulkanShaderObjectCacheType CacheType, const FShaderObjectCacheKey& CacheKey) const
{
	const int32 KeyIndex = (CacheType == EVulkanShaderObjectCacheType::Linked) ? (int32)ShaderStage::GetStageForFrequency(Frequency) : 0;

	// The low half of a shader key is the SPIR-V size, always a multiple of 4, the high half is the CRC of the code
	return (int32)(CacheKey.ShaderKeys[KeyIndex] >> 32) & (NumShards - 1);
}

FVulkanShaderObjectManager::FCache& FVulkanShaderObjectManager::GetCache(EShaderFrequency Frequency, EVulkanShaderObjectCacheType CacheType, const FShaderObjectCacheKey& CacheKey)
{
	check(Frequency < NumCachedFrequencies);
	return Caches[Frequency][(int32)CacheType][GetShardIndex(Frequency, CacheType, CacheKey)];
}

FString FVulkanShaderObjectManager::GetCacheFilename(EShaderFrequency Frequency, EVulkanShaderObjectCacheType CacheType, int32 ShardIndex) const
{
	const VkPhysicalDeviceProperties& DeviceProperties = Device.GetDeviceProperties();
	FString Filename = FString::Printf(TEXT("%s.%s.vkso.%x.%x.%s"),
		GetShaderFrequencyString(Frequency, /*bIncludePrefix*/ false),
		GVulkanShaderObjectCacheNames[(int32)CacheType],
		DeviceProperties.vendorID, DeviceProperties.deviceID, *BinaryCompatibilitySuffix);

	// The shard count is part of the name so files written with another shard count are treated as stale
	if (NumShards > 1)
	{
		Filename += FString::Printf(TEXT(".%02dof%02d"), ShardIndex, NumShards);
	}
	return CacheFolder / Filename;
}

void FVulkanShaderObjectManager::PruneStaleCacheFiles()
{
	if (GVulkanShaderObjectCachePruneStaleFiles == 0)
	{
		return;
	}

	// In device-only mode the prefix includes the vendor/device id, so caches created by
	// other GPUs in the system survive a GPU switch.
	const VkPhysicalDeviceProperties& DeviceProperties = Device.GetDeviceProperties();
	const FString PrefixSuffix = (GVulkanShaderObjectCachePruneStaleFiles == 2)
		? FString::Printf(TEXT(".vkso.%x.%x."), DeviceProperties.vendorID, DeviceProperties.deviceID)
		: FString(TEXT(".vkso."));

	TSet<FString> ExpectedLeafNames;
	ForEachCache([this, &ExpectedLeafNames](EShaderFrequency Frequency, EVulkanShaderObjectCacheType CacheType, int32 ShardIndex, FCache& Cache)
	{
		ExpectedLeafNames.Add(FPaths::GetCleanFilename(GetCacheFilename(Frequency, CacheType, ShardIndex)));
	});

	TArray<FString> FoundFiles;
	IFileManager::Get().FindFiles(FoundFiles, *(CacheFolder / TEXT("*.vkso.*")), true, false);

	for (const FString& FoundFile : FoundFiles)
	{
		bool bDeleted = false;
		for (int32 FrequencyIndex = 0; (FrequencyIndex < NumCachedFrequencies) && !bDeleted; ++FrequencyIndex)
		{
			for (int32 CacheTypeIndex = 0; (CacheTypeIndex < NumCachedTypes) && !bDeleted; ++CacheTypeIndex)
			{
				const FString Prefix = FString::Printf(TEXT("%s.%s%s"),
					GetShaderFrequencyString((EShaderFrequency)FrequencyIndex, /*bIncludePrefix*/ false), GVulkanShaderObjectCacheNames[CacheTypeIndex], *PrefixSuffix);
				if (FoundFile.StartsWith(Prefix) && !ExpectedLeafNames.Contains(FoundFile))
				{
					UE_LOGF(LogVulkanRHI, Display, "FVulkanShaderObjectManager: deleting stale cache file '%ls'", *FoundFile);
					IFileManager::Get().Delete(*(CacheFolder / FoundFile));
					bDeleted = true;
				}
			}
		}
	}
}

void FVulkanShaderObjectManager::LoadCacheFile(EShaderFrequency Frequency, EVulkanShaderObjectCacheType CacheType, int32 ShardIndex)
{
	check(Frequency < NumCachedFrequencies);
	const FString Filename = GetCacheFilename(Frequency, CacheType, ShardIndex);

	TArray<uint8> FileData;
	if (!FFileHelper::LoadFileToArray(FileData, *Filename, FILEREAD_Silent))
	{
		return;
	}

	FCache& Cache = Caches[Frequency][(int32)CacheType][ShardIndex];
	FMemoryReader Ar(FileData);

	auto DiscardCache = [&]()
	{
		UE_LOGF(LogVulkanRHI, Warning, "FVulkanShaderObjectManager: discarding invalid cache file '%ls'", *Filename);
		FRWScopeLock WriteLock(Cache.Lock, SLT_Write);
		for (const auto& Pair : Cache.Entries)
		{
			TotalCacheSize -= Pair.Value->GetSize();
		}
		Cache.Entries.Empty();
	};

	uint32 Magic = 0;
	uint32 Version = 0;
	uint32 EntryCount = 0;
	Ar << Magic << Version << EntryCount;
	if (Ar.IsError() || (Magic != GVulkanShaderObjectCacheMagic) || (Version != GVulkanShaderObjectCacheVersion))
	{
		DiscardCache();
		return;
	}

	uint64 LoadedBytes = 0;
	for (uint32 EntryIndex = 0; EntryIndex < EntryCount; ++EntryIndex)
	{
		FShaderObjectCacheKey CacheKey;
		uint64 LastUsedTicks = 0;
		uint64 DataSize = 0;
		Ar.Serialize(CacheKey.ShaderKeys, sizeof(CacheKey.ShaderKeys));
		Ar.Serialize(CacheKey.SpecializationHashes, sizeof(CacheKey.SpecializationHashes));
		Ar << LastUsedTicks << DataSize;
		if (Ar.IsError() || (DataSize == 0) || (DataSize > (uint64)FileData.Num()) || (GetShardIndex(Frequency, CacheType, CacheKey) != ShardIndex))
		{
			DiscardCache();
			return;
		}

		TUniquePtr<FCacheEntry> Entry = MakeUnique<FCacheEntry>();
		Entry->LastUsedTicks = LastUsedTicks;
		Entry->Data.SetNumUninitialized(DataSize);
		Ar.Serialize(Entry->Data.GetData(), DataSize);
		if (Ar.IsError())
		{
			DiscardCache();
			return;
		}

		LoadedBytes += Entry->GetSize();
		TotalCacheSize += Entry->GetSize();

		FRWScopeLock WriteLock(Cache.Lock, SLT_Write);
		Cache.Entries.Add(CacheKey, MoveTemp(Entry));
	}

	UE_LOGF(LogVulkanRHI, Display, "FVulkanShaderObjectManager: loaded %d entries from '%ls' (%.2f MiB)", EntryCount, *Filename, (float)LoadedBytes / (1024.0f*1024.0f));
}

void FVulkanShaderObjectManager::SaveCacheFile(EShaderFrequency Frequency, EVulkanShaderObjectCacheType CacheType, int32 ShardIndex)
{
	check(Frequency < NumCachedFrequencies);
	FCache& Cache = Caches[Frequency][(int32)CacheType][ShardIndex];

	// Cleared before serializing: entries added while we hold the read lock will re-mark it.
	Cache.bDirty = false;

	constexpr int64 FileHeaderSize = 3 * sizeof(uint32); // Magic, Version, EntryCount
	constexpr int64 EntryHeaderSize = sizeof(FShaderObjectCacheKey::ShaderKeys) + sizeof(FShaderObjectCacheKey::SpecializationHashes) + 2 * sizeof(uint64); // Key, LastUsedTicks, DataSize

	TArray<uint8> FileData;
	FMemoryWriter Ar(FileData);
	uint32 EntryCount = 0;
	{
		FRWScopeLock ReadLock(Cache.Lock, SLT_ReadOnly);
		EntryCount = Cache.Entries.Num();

		// Growing the array while serializing re-copies everything written so far and leaves slack in the buffer
		int64 FileSize = FileHeaderSize;
		for (const auto& Pair : Cache.Entries)
		{
			FileSize += EntryHeaderSize + Pair.Value->Data.Num();
		}
		FileData.Reserve(IntCastChecked<int32>(FileSize));

		uint32 Magic = GVulkanShaderObjectCacheMagic;
		uint32 Version = GVulkanShaderObjectCacheVersion;
		Ar << Magic << Version << EntryCount;

		for (auto& Pair : Cache.Entries)
		{
			FShaderObjectCacheKey CacheKey = Pair.Key;
			uint64 LastUsedTicks = Pair.Value->LastUsedTicks.load(std::memory_order_relaxed);
			uint64 DataSize = Pair.Value->Data.Num();
			Ar.Serialize(CacheKey.ShaderKeys, sizeof(CacheKey.ShaderKeys));
			Ar.Serialize(CacheKey.SpecializationHashes, sizeof(CacheKey.SpecializationHashes));
			Ar << LastUsedTicks << DataSize;
			Ar.Serialize(Pair.Value->Data.GetData(), DataSize);
		}

		checkSlow(FileData.Num() == FileSize);
	}

	const FString Filename = GetCacheFilename(Frequency, CacheType, ShardIndex);
	const FString TempFilename = Filename + TEXT(".tmp");
	if (FFileHelper::SaveArrayToFile(FileData, *TempFilename) && IFileManager::Get().Move(*Filename, *TempFilename))
	{
		UE_LOGF(LogVulkanRHI, Display, "FVulkanShaderObjectManager: saved %d entries to '%ls' (%.2f MiB)", EntryCount, *Filename, (float)FileData.Num() / (1024.0f*1024.0f));
	}
	else
	{
		UE_LOGF(LogVulkanRHI, Error, "FVulkanShaderObjectManager: failed to save cache file '%ls'", *Filename);
		Cache.bDirty = true;
	}
}

void FVulkanShaderObjectManager::Save()
{
	if (!bCacheEnabled)
	{
		return;
	}

	SCOPED_NAMED_EVENT_TEXT("VulkanSO_Save", FColor::Orange);

	FScopeLock Lock(&SaveCS);

	// The autosave task could be writing one of the files we are about to write
	if (AutoSaveTask.IsValid() && !AutoSaveTask->IsComplete())
	{
		AutoSaveTask->Wait();
	}

	ForEachCache([this](EShaderFrequency Frequency, EVulkanShaderObjectCacheType CacheType, int32 ShardIndex, FCache& Cache)
	{
		if (Cache.bDirty)
		{
			SaveCacheFile(Frequency, CacheType, ShardIndex);
		}
	});

	LastSaveTime = FPlatformTime::Seconds();
}

void FVulkanShaderObjectManager::Tick()
{
	if (!bCacheEnabled || (GVulkanShaderObjectCacheAutoSaveInterval <= 0))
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

	if ((FPlatformTime::Seconds() - LastSaveTime) < (double)GVulkanShaderObjectCacheAutoSaveInterval)
	{
		return;
	}

	// Each task builds a full snapshot of its shard, so only one shard is written per interval. Resuming the search after
	// the last saved shard keeps a frequently dirtied shard from starving the others.
	const int32 NumCaches = NumCachedFrequencies * NumCachedTypes * NumShards;
	for (int32 Offset = 0; Offset < NumCaches; ++Offset)
	{
		const int32 CacheIndex = (NextAutoSaveCacheIndex + Offset) % NumCaches;
		const EShaderFrequency Frequency = (EShaderFrequency)(CacheIndex / (NumCachedTypes * NumShards));
		const EVulkanShaderObjectCacheType CacheType = (EVulkanShaderObjectCacheType)((CacheIndex / NumShards) % NumCachedTypes);
		const int32 ShardIndex = CacheIndex % NumShards;
		if (!Caches[Frequency][(int32)CacheType][ShardIndex].bDirty.load(std::memory_order_relaxed))
		{
			continue;
		}

		AutoSaveTask = FFunctionGraphTask::CreateAndDispatchWhenReady(
			[this, Frequency, CacheType, ShardIndex]()
			{
				VKSO_SCOPED_NAMED_EVENT_TEXT("VulkanSO_AutoSave");
				SaveCacheFile(Frequency, CacheType, ShardIndex);
			}, TStatId(), nullptr, ENamedThreads::AnyBackgroundThreadNormalTask);

		NextAutoSaveCacheIndex = (CacheIndex + 1) % NumCaches;
		LastSaveTime = FPlatformTime::Seconds();
		return;
	}
}

void FVulkanShaderObjectManager::EvictLeastRecentlyUsed()
{
	const uint64 Budget = (uint64)GVulkanShaderObjectCacheMaxSizeMB << 20;
	if (TotalCacheSize <= Budget)
	{
		return;
	}

	SCOPED_NAMED_EVENT_TEXT("VulkanSO_EvictLeastRecentlyUsed", FColor::Orange);

	struct FEvictionCandidate
	{
		int32 FrequencyIndex;
		int32 CacheIndex;
		int32 ShardIndex;
		FShaderObjectCacheKey CacheKey;
		uint64 LastUsedTicks;
	};

	TArray<FEvictionCandidate> Candidates;
	ForEachCache([&Candidates](EShaderFrequency Frequency, EVulkanShaderObjectCacheType CacheType, int32 ShardIndex, FCache& Cache)
	{
		FRWScopeLock ReadLock(Cache.Lock, SLT_ReadOnly);
		Candidates.Reserve(Candidates.Num() + Cache.Entries.Num());
		for (const auto& Pair : Cache.Entries)
		{
			Candidates.Add({ Frequency, (int32)CacheType, ShardIndex, Pair.Key, Pair.Value->LastUsedTicks.load(std::memory_order_relaxed) });
		}
	});

	Candidates.Sort([](const FEvictionCandidate& A, const FEvictionCandidate& B) { return A.LastUsedTicks < B.LastUsedTicks; });

	int32 EvictedCount = 0;
	for (const FEvictionCandidate& Candidate : Candidates)
	{
		if (TotalCacheSize <= Budget)
		{
			break;
		}

		FCache& Cache = Caches[Candidate.FrequencyIndex][Candidate.CacheIndex][Candidate.ShardIndex];
		FRWScopeLock WriteLock(Cache.Lock, SLT_Write);
		TUniquePtr<FCacheEntry> RemovedEntry;
		if (Cache.Entries.RemoveAndCopyValue(Candidate.CacheKey, RemovedEntry))
		{
			TotalCacheSize -= RemovedEntry->GetSize();
			Cache.bDirty = true;
			++EvictedCount;
			INC_DWORD_STAT(STAT_VulkanShaderObjectCacheEvictions);
		}
	}

	UE_LOGF(LogVulkanRHI, Display, "FVulkanShaderObjectManager: evicted %d entries, cache size now %llu bytes", EvictedCount, TotalCacheSize.load());
}

bool FVulkanShaderObjectManager::CreateFromBinaries(EVulkanShaderObjectCacheType CacheType, TConstArrayView<EShaderFrequency> ShaderFrequencies, const FShaderObjectCacheKey& CacheKey, TConstArrayView<VkShaderCreateInfoEXT> CreateInfos, TArrayView<VkShaderEXT> OutShaderObjects)
{
	check((ShaderFrequencies.Num() == CreateInfos.Num()) && (ShaderFrequencies.Num() == OutShaderObjects.Num()));

	if (!IsCacheTypeEnabled(CacheType))
	{
		return false;
	}

	// Copy the binaries out so the caches stay unlocked during creation, eviction can't free data the driver reads
	TArray<TArray<uint8>, TInlineAllocator<ShaderStage::MaxActiveGraphicStages>> Binaries;
	Binaries.SetNum(CreateInfos.Num());
	for (int32 StageIndex = 0; StageIndex < CreateInfos.Num(); ++StageIndex)
	{
		check(ShaderFrequencies[StageIndex] < NumCachedFrequencies);
		FCache& Cache = GetCache(ShaderFrequencies[StageIndex], CacheType, CacheKey);
		FRWScopeLock ReadLock(Cache.Lock, SLT_ReadOnly);
		const TUniquePtr<FCacheEntry>* FoundEntry = Cache.Entries.Find(CacheKey);
		if (!FoundEntry)
		{
			INC_DWORD_STAT(STAT_VulkanShaderObjectCacheMisses);
			return false;
		}
		(*FoundEntry)->LastUsedTicks.store(FDateTime::UtcNow().GetTicks(), std::memory_order_relaxed);
		Binaries[StageIndex] = (*FoundEntry)->Data;
	}

	// Binaries of a linked group must be recreated together, swap the code type in a single creation call
	TArray<VkShaderCreateInfoEXT, TInlineAllocator<ShaderStage::MaxActiveGraphicStages>> BinaryCreateInfos(CreateInfos.GetData(), CreateInfos.Num());
	for (int32 StageIndex = 0; StageIndex < BinaryCreateInfos.Num(); ++StageIndex)
	{
		BinaryCreateInfos[StageIndex].codeType = VK_SHADER_CODE_TYPE_BINARY_EXT;
		BinaryCreateInfos[StageIndex].codeSize = (size_t)Binaries[StageIndex].Num();
		BinaryCreateInfos[StageIndex].pCode = Binaries[StageIndex].GetData();
	}

	const VkResult Result = VulkanRHI::vkCreateShadersEXT(Device.GetHandle(), BinaryCreateInfos.Num(), BinaryCreateInfos.GetData(), VULKAN_CPU_ALLOCATOR, OutShaderObjects.GetData());
	if (Result == VK_SUCCESS)
	{
		INC_DWORD_STAT_BY(STAT_VulkanShaderObjectCacheHits, OutShaderObjects.Num());
		return true;
	}

	// VK_INCOMPATIBLE_SHADER_BINARY_EXT or any other failure: drop the stale entries and recompile from spirv
	UE_LOGF(LogVulkanRHI, Verbose, "FVulkanShaderObjectManager: stored binaries were rejected (%d), recompiling shader objects", (int32)Result);
	for (int32 StageIndex = 0; StageIndex < OutShaderObjects.Num(); ++StageIndex)
	{
		if (OutShaderObjects[StageIndex] != VK_NULL_HANDLE)
		{
			VulkanRHI::vkDestroyShaderEXT(Device.GetHandle(), OutShaderObjects[StageIndex], VULKAN_CPU_ALLOCATOR);
			OutShaderObjects[StageIndex] = VK_NULL_HANDLE;
		}

		FCache& Cache = GetCache(ShaderFrequencies[StageIndex], CacheType, CacheKey);
		FRWScopeLock WriteLock(Cache.Lock, SLT_Write);
		TUniquePtr<FCacheEntry> RemovedEntry;
		if (Cache.Entries.RemoveAndCopyValue(CacheKey, RemovedEntry))
		{
			TotalCacheSize -= RemovedEntry->GetSize();
			Cache.bDirty = true;
		}
	}

	return false;
}

void FVulkanShaderObjectManager::CaptureBinaries(EVulkanShaderObjectCacheType CacheType, TConstArrayView<EShaderFrequency> ShaderFrequencies, const FShaderObjectCacheKey& CacheKey, TConstArrayView<VkShaderEXT> ShaderObjects)
{
	check(ShaderFrequencies.Num() == ShaderObjects.Num());
	if (!IsCacheTypeEnabled(CacheType))
	{
		return;
	}

	VKSO_SCOPED_NAMED_EVENT_TEXT("VulkanSO_CaptureBinaries");

	const uint64 NowTicks = FDateTime::UtcNow().GetTicks();
	for (int32 StageIndex = 0; StageIndex < ShaderObjects.Num(); ++StageIndex)
	{
		size_t DataSize = 0;
		if ((VulkanRHI::vkGetShaderBinaryDataEXT(Device.GetHandle(), ShaderObjects[StageIndex], &DataSize, nullptr) != VK_SUCCESS) || (DataSize == 0))
		{
			continue;
		}

		TUniquePtr<FCacheEntry> Entry = MakeUnique<FCacheEntry>();
		Entry->LastUsedTicks = NowTicks;
		Entry->Data.SetNumUninitialized(DataSize);
		if (VulkanRHI::vkGetShaderBinaryDataEXT(Device.GetHandle(), ShaderObjects[StageIndex], &DataSize, Entry->Data.GetData()) != VK_SUCCESS)
		{
			continue;
		}

		FCache& Cache = GetCache(ShaderFrequencies[StageIndex], CacheType, CacheKey);
		FRWScopeLock WriteLock(Cache.Lock, SLT_Write);
		if (!Cache.Entries.Contains(CacheKey))
		{
			TotalCacheSize += Entry->GetSize();
			Cache.Entries.Add(CacheKey, MoveTemp(Entry));
			Cache.bDirty = true;
		}
	}

	if (TotalCacheSize > ((uint64)GVulkanShaderObjectCacheMaxSizeMB << 20))
	{
		EvictLeastRecentlyUsed();
	}
}

void FVulkanShaderObjectManager::CreateCachedShaderObject(VkShaderCreateInfoEXT& ShaderCreateInfo, FVulkanShader& VulkanShader, uint32 SpecializationHash, VkShaderEXT& OutShaderObject)
{
	const EShaderFrequency Frequency = VulkanShader.Frequency;
	const EVulkanShaderObjectCacheType CacheType = EVulkanShaderObjectCacheType::Individual;
	FShaderObjectCacheKey CacheKey;
	CacheKey.ShaderKeys[0] = VulkanShader.GetShaderKey();
	CacheKey.SpecializationHashes[0] = SpecializationHash;

	if (CreateFromBinaries(CacheType, MakeArrayView(&Frequency, 1), CacheKey, MakeArrayView(&ShaderCreateInfo, 1), MakeArrayView(&OutShaderObject, 1)))
	{
		return;
	}

	VERIFYVULKANRESULT(VulkanRHI::vkCreateShadersEXT(Device.GetHandle(), 1, &ShaderCreateInfo, VULKAN_CPU_ALLOCATOR, &OutShaderObject));
	CaptureBinaries(CacheType, MakeArrayView(&Frequency, 1), CacheKey, MakeArrayView(&OutShaderObject, 1));
}

static VkShaderStageFlags GetPossibleNextStages(FVulkanDevice& Device, VkShaderStageFlagBits Stage)
{
	switch (Stage)
	{
	case VK_SHADER_STAGE_VERTEX_BIT:
		return Device.GetPhysicalDeviceFeatures().GetCore10().geometryShader ?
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
			VKSO_SCOPED_NAMED_EVENT_TEXT("VulkanSO_CreateShaderObject_Async");
			ShaderObjectManager->InternalCreateShaderObject(VulkanShader);
		});
		AsyncTasks.Emplace(&VulkanShader);
	}
	else
	{
		VKSO_SCOPED_NAMED_EVENT_TEXT("VulkanSO_CreateShaderObject");
		InternalCreateShaderObject(VulkanShader);
	}
}

void FVulkanShaderObjectManager::CreateSpecializedShaderObjects(VkShaderCreateInfoEXT& ShaderCreateInfo, FVulkanShader& Shader)
{
	VKSO_SCOPED_NAMED_EVENT_TEXT("VulkanSO_CreateSpecializedShaderObjects");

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

				const uint32 SpecConstHash = GetArrayHash(SpecValues.GetData(), SpecValues.Num());
				VkShaderEXT SpecializedShaderObject = VK_NULL_HANDLE;
				CreateCachedShaderObject(ShaderCreateInfo, Shader, SpecConstHash, SpecializedShaderObject);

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

// Stages shader bundles dispatch, the usage is stored on the RHI shader
static bool HasShaderBundleUsage(const FVulkanShader& VulkanShader)
{
	switch (VulkanShader.Frequency)
	{
	case SF_Compute:
		return static_cast<const FVulkanComputeShader&>(VulkanShader).HasShaderBundleUsage();
	case SF_Vertex:
		return static_cast<const FVulkanVertexShader&>(VulkanShader).HasShaderBundleUsage();
	case SF_Pixel:
		return static_cast<const FVulkanPixelShader&>(VulkanShader).HasShaderBundleUsage();
#if PLATFORM_SUPPORTS_MESH_SHADERS
	case SF_Mesh:
		return static_cast<const FVulkanMeshShader&>(VulkanShader).HasShaderBundleUsage();
#endif
	default:
		return false;
	}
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

	if (HasShaderBundleUsage(VulkanShader) && Device.GetOptionalExtensions().HasEXTDeviceGeneratedCommands)
	{
		ShaderCreateInfo.flags |= VK_SHADER_CREATE_INDIRECT_BINDABLE_BIT_EXT;
	}

	check((VulkanShader.ShaderObject == VK_NULL_HANDLE) && VulkanShader.SpecializedShaderObjects.IsEmpty());
	if (VulkanShader.GetCodeHeader().SpecializationConstantData.Values.IsEmpty())
	{
		CreateCachedShaderObject(ShaderCreateInfo, VulkanShader, FVulkanShader::GUnspecializedHash, VulkanShader.ShaderObject);
		if (!VulkanShader.GetCodeHeader().DebugName.IsEmpty())
		{
			VULKAN_SET_DEBUG_NAME(Device, VK_OBJECT_TYPE_SHADER_EXT, VulkanShader.ShaderObject, TEXT("%s"), *VulkanShader.GetCodeHeader().DebugName);
		}
	}
	else
	{
		CreateSpecializedShaderObjects(ShaderCreateInfo, VulkanShader);
	}

	// Graphics stages still need their SPIR-V for linked shader objects, but compute source isn't needed anymore.
	// NOTE: GPU crash debugging keeps it so crash dumps can be associated with the shaders.
	if (GVulkanShaderObjectFreeComputeSource && (VulkanShader.Frequency == SF_Compute) && !UE::RHI::UseGPUCrashDebugging())
	{
		VulkanShader.FreeSpirvCode();
	}

	{
		FScopeLock ScopeLock(&AsyncTaskLock);
		AsyncTasks.Remove(&VulkanShader);
	}
}

void FVulkanShaderObjectManager::CreateLinkedShaderObjects(FVulkanGraphicsPipelineState& GraphicsPipelineState, FGraphicsPipelineStateInitializer::EPSOPrecacheCompileType PSOCompileType)
{
	if (ShouldLinkShaderObjects(PSOCompileType))
	{
		QueueLinkedShaderObjects(GraphicsPipelineState);
	}
}

void FVulkanShaderObjectManager::WaitForLinkedShaderObjects(FVulkanGraphicsPipelineState& GraphicsPipelineState)
{
	VKSO_SCOPED_NAMED_EVENT_TEXT("VulkanSO_WaitForLinkedShaderObjects");

	QueueLinkedShaderObjects(GraphicsPipelineState);

	// Linking tasks form a serial chain, so the completion of the last task covers every task queued before it. Another thread
	// can flag the PSO as queued before it dispatches its task, keep polling until that task shows up in the chain.
	while (GraphicsPipelineState.LinkedShaderObjectState.load(std::memory_order_acquire) != FVulkanGraphicsPipelineState::ELinkedShaderObjectState::Available)
	{
		FGraphEventRef LastTask;
		{
			FScopeLock Lock(&LinkingTaskCS);
			LastTask = LastLinkedShaderTask;
		}

		if (LastTask.IsValid() && !LastTask->IsComplete())
		{
			LastTask->Wait();
		}
		else
		{
			FPlatformProcess::Yield();
		}
	}
}

void FVulkanShaderObjectManager::QueueLinkedShaderObjects(FVulkanGraphicsPipelineState& GraphicsPipelineState)
{
	// Make sure we only queue once
	FVulkanGraphicsPipelineState::ELinkedShaderObjectState ExpectedState = FVulkanGraphicsPipelineState::ELinkedShaderObjectState::NotAvailable;
	if (!GraphicsPipelineState.LinkedShaderObjectState.compare_exchange_strong(ExpectedState, FVulkanGraphicsPipelineState::ELinkedShaderObjectState::Queued))
	{
		return;
	}

	INC_DWORD_STAT(STAT_VulkanShaderObjectLinkingTasksInFlight);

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
			VKSO_SCOPED_NAMED_EVENT_TEXT("VulkanSO_CreateLinkedShaderObjects");

			TStaticArray<FVulkanShader*, ShaderStage::NumGraphicsStages> ShaderArray = PipelineStateRef->GetShaderArray();

			constexpr uint32 MaxStages = ShaderStage::MaxActiveGraphicStages;
			TStaticArray<VkShaderCreateInfoEXT, MaxStages> ShaderCreateInfos;
			ANSICHAR EntryPoint[MaxStages * 24];
			TStaticArray<VkShaderDescriptorSetAndBindingMappingInfoEXT, MaxStages> BindingMappingInfos;
			TStaticArray<VkPipelineShaderStageRequiredSubgroupSizeCreateInfo, MaxStages> RequiredSubgroupSizeCreateInfos;
			TStaticArray<VkSpecializationInfo, MaxStages> SpecializationInfos;
			TArray<FVulkanShader::FSpirvCode, TInlineAllocator<MaxStages>> ShaderCode;
			uint32 StagesUsed = 0;

			FShaderObjectCacheKey CacheKey;
			TArray<EShaderFrequency, TInlineAllocator<MaxStages>> CacheFrequencies;

			auto SetStage = [&](ShaderStage::EStage Stage)
			{
				if (FVulkanShader* Shader = ShaderArray[Stage])
				{
					check(StagesUsed < MaxStages);

					CacheKey.ShaderKeys[Stage] = Shader->GetShaderKey();
					CacheFrequencies.Add(Shader->Frequency);

					const VkSpecializationInfo* SpecializationInfo = nullptr;
					const FSpecializationContainerType& StageSpecializationConstants = PipelineStateRef->GetStageSpecializationConstants(Stage);
					if (StageSpecializationConstants.Num())
					{
						checkf(StageSpecializationConstants.Num() < GMaxNumSpecializationConstants,
							TEXT("Exceeded maximum number of specialization constants!  Raise GMaxNumSpecializationConstants."));

						CacheKey.SpecializationHashes[Stage] = GetArrayHash(StageSpecializationConstants.GetData(), StageSpecializationConstants.Num());
						SpecializationInfos[StagesUsed] = {
							.mapEntryCount = (uint32)StageSpecializationConstants.Num(),
							.pMapEntries = GSpecializationMapEntries.GetData(),
							.dataSize = StageSpecializationConstants.NumBytes(),
							.pData = StageSpecializationConstants.GetData()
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
			if (!CreateFromBinaries(EVulkanShaderObjectCacheType::Linked, CacheFrequencies, CacheKey, MakeArrayView(ShaderCreateInfos.GetData(), StagesUsed), PipelineStateRef->ShaderObjects))
			{
				VERIFYVULKANRESULT(VulkanRHI::vkCreateShadersEXT(Device.GetHandle(), StagesUsed, ShaderCreateInfos.GetData(), VULKAN_CPU_ALLOCATOR, PipelineStateRef->ShaderObjects.GetData()));
				CaptureBinaries(EVulkanShaderObjectCacheType::Linked, CacheFrequencies, CacheKey, PipelineStateRef->ShaderObjects);
			}

			// Create an array of stage flags to accelerate binding
			PipelineStateRef->ShaderObjectStages.SetNum(StagesUsed);
			for (uint32 StagesIndex = 0; StagesIndex < StagesUsed; ++StagesIndex)
			{
				PipelineStateRef->ShaderObjectStages[StagesIndex] = ShaderCreateInfos[StagesIndex].stage;
			}

			// Indicate that this pipeline can start using linked shader objects
			PipelineStateRef->LinkedShaderObjectState = FVulkanGraphicsPipelineState::ELinkedShaderObjectState::Available;

			DEC_DWORD_STAT(STAT_VulkanShaderObjectLinkingTasksInFlight);
		}, TStatId(), &Prerequisites, ENamedThreads::AnyBackgroundThreadNormalTask);


	LastLinkedShaderTask = NewTask;
}

