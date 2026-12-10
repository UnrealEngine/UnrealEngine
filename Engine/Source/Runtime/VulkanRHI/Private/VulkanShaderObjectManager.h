// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VulkanPlatform.h"
#include "VulkanCommon.h"
#include "RHIResources.h"

#include <atomic>

class FVulkanDevice;
class FVulkanShader;
class FVulkanGraphicsPipelineState;

enum class EVulkanShaderObjectCacheType : uint8
{
	Individual, // Individual shader objects, one cache file per stage
	Linked,     // Stages of linked shader object groups, one cache file per stage with entries keyed on the linking combination
	Count
};

enum class EVulkanShaderObjectCacheMode : uint8
{
	Disabled,        // No disk caching of shader object binaries
	CacheAll,        // Cache individual shader objects and the stages of linked shader object groups
	IndividualOnly,  // Only cache individual shader objects
	LinkedOnly,      // Only cache the stages of linked shader object groups
	Count
};

class FVulkanShaderObjectManager
{
public:
	static constexpr int32 NumCachedFrequencies = SF_NumStandardFrequencies;
	static constexpr int32 NumCachedTypes = (int32)EVulkanShaderObjectCacheType::Count;

	FVulkanShaderObjectManager(FVulkanDevice& InDevice);
	~FVulkanShaderObjectManager();

	void CreateShaderObject(FVulkanShader& VulkanShader);
	void CreateLinkedShaderObjects(FVulkanGraphicsPipelineState& PSO, FGraphicsPipelineStateInitializer::EPSOPrecacheCompileType PSOCompileType);

	// Queues linking regardless of r.Vulkan.ShaderObject.LinkedShaders and blocks until the linked shader objects of the PSO are available.
	// Linking tasks run one at a time, so this can also wait on every linking task queued before it.
	void WaitForLinkedShaderObjects(FVulkanGraphicsPipelineState& PSO);

	bool ShouldLinkShaderObjects(FGraphicsPipelineStateInitializer::EPSOPrecacheCompileType PSOCompileType);

	// Debug mode driven by r.Vulkan.ShaderObject.LinkedShadersOnly, graphics PSOs never bind individual shader objects.
	bool UseLinkedShadersOnly() const;

	// Per cache type toggle driven by r.Vulkan.ShaderObject.BinaryCache.Mode. Files of
	// disabled types are neither loaded nor deleted, switching modes keeps their data.
	bool IsCacheTypeEnabled(EVulkanShaderObjectCacheType CacheType) const;

	void InitAndLoad();

	// Each time the autosave interval elapses, writes the next dirty cache from a background task.
	void Tick();

	// Saves all dirty caches to disk synchronously, after waiting for any in-flight autosave.
	void Save();

private:
	// Identifies a cached shader object binary. Individual shader objects only fill the first slot,
	// stages of linked groups fill one slot per stage so the key is unique to the linking combination.
	struct FShaderObjectCacheKey
	{
		uint64 ShaderKeys[ShaderStage::NumGraphicsStages] = {};
		uint32 SpecializationHashes[ShaderStage::NumGraphicsStages] = {};

		bool operator==(const FShaderObjectCacheKey& Other) const
		{
			return (FMemory::Memcmp(ShaderKeys, Other.ShaderKeys, sizeof(ShaderKeys)) == 0) &&
				(FMemory::Memcmp(SpecializationHashes, Other.SpecializationHashes, sizeof(SpecializationHashes)) == 0);
		}

		friend uint32 GetTypeHash(const FShaderObjectCacheKey& In)
		{
			return FCrc::MemCrc32(In.SpecializationHashes, sizeof(In.SpecializationHashes), FCrc::MemCrc32(In.ShaderKeys, sizeof(In.ShaderKeys)));
		}
	};

	struct FCacheEntry
	{
		TArray<uint8> Data;
		std::atomic<uint64> LastUsedTicks{ 0 };

		uint64 GetSize() const
		{
			return (uint64)Data.Num();
		}
	};

	struct FCache
	{
		TMap<FShaderObjectCacheKey, TUniquePtr<FCacheEntry>> Entries;
		FRWLock Lock;
		std::atomic<bool> bDirty{ false };
	};

	void InternalCreateShaderObject(FVulkanShader& VulkanShader);
	void CreateSpecializedShaderObjects(VkShaderCreateInfoEXT& InCreateInfo, FVulkanShader& Shader);
	void CreateCachedShaderObject(VkShaderCreateInfoEXT& ShaderCreateInfo, FVulkanShader& VulkanShader, uint32 SpecializationHash, VkShaderEXT& OutShaderObject);

	// Creates the shader objects from cached binaries, all stages in a single call. Returns false on any miss or rejected binary.
	bool CreateFromBinaries(EVulkanShaderObjectCacheType CacheType, TConstArrayView<EShaderFrequency> ShaderFrequencies, const FShaderObjectCacheKey& CacheKey, TConstArrayView<VkShaderCreateInfoEXT> CreateInfos, TArrayView<VkShaderEXT> OutShaderObjects);
	// Retrieves the binaries of freshly created shader objects and stores each in its stage's cache.
	void CaptureBinaries(EVulkanShaderObjectCacheType CacheType, TConstArrayView<EShaderFrequency> ShaderFrequencies, const FShaderObjectCacheKey& CacheKey, TConstArrayView<VkShaderEXT> ShaderObjects);

	// Dispatches the linking task of a PSO unless one was already queued for it, without checking ShouldLinkShaderObjects().
	void QueueLinkedShaderObjects(FVulkanGraphicsPipelineState& PSO);

	// Picks the shard holding a key from the stage key of the cache's frequency, so all variants of a shader share a shard.
	int32 GetShardIndex(EShaderFrequency Frequency, EVulkanShaderObjectCacheType CacheType, const FShaderObjectCacheKey& CacheKey) const;
	FCache& GetCache(EShaderFrequency Frequency, EVulkanShaderObjectCacheType CacheType, const FShaderObjectCacheKey& CacheKey);

	FString GetCacheFilename(EShaderFrequency Frequency, EVulkanShaderObjectCacheType CacheType, int32 ShardIndex) const;
	void PruneStaleCacheFiles();
	void LoadCacheFile(EShaderFrequency Frequency, EVulkanShaderObjectCacheType CacheType, int32 ShardIndex);
	// Serializes a shard and writes it through a temp file, clearing its dirty flag. Safe to call off the RHI thread.
	void SaveCacheFile(EShaderFrequency Frequency, EVulkanShaderObjectCacheType CacheType, int32 ShardIndex);
	void EvictLeastRecentlyUsed();

	void ForEachCache(TFunction<void(EShaderFrequency, EVulkanShaderObjectCacheType, int32, FCache&)>&& InFunction)
	{
		for (int32 FrequencyIndex = 0; FrequencyIndex < NumCachedFrequencies; ++FrequencyIndex)
		{
			for (int32 CacheTypeIndex = 0; CacheTypeIndex < NumCachedTypes; ++CacheTypeIndex)
			{
				TArray<FCache>& Shards = Caches[FrequencyIndex][CacheTypeIndex];
				for (int32 ShardIndex = 0; ShardIndex < Shards.Num(); ++ShardIndex)
				{
					InFunction((EShaderFrequency)FrequencyIndex, (EVulkanShaderObjectCacheType)CacheTypeIndex, ShardIndex, Shards[ShardIndex]);
				}
			}
		}
	}

	FVulkanDevice& Device;

	FCriticalSection AsyncTaskLock;
	TSet<TRefCountPtr<FVulkanShader>> AsyncTasks;

	FCriticalSection LinkingTaskCS;
	FGraphEventRef LastLinkedShaderTask;

	// Sized once at construction and never resized, FCache holds a lock and must not move while in use
	TArray<FCache> Caches[NumCachedFrequencies][NumCachedTypes];
	const int32 NumShards;
	std::atomic<uint64> TotalCacheSize{ 0 };
	const FString CacheFolder;
	FString BinaryCompatibilitySuffix;

	FCriticalSection SaveCS;
	FGraphEventRef AutoSaveTask;
	int32 NextAutoSaveCacheIndex = 0;
	double LastSaveTime = 0.0;

	bool bCacheEnabled = false;
};
