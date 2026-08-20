// Copyright Epic Games, Inc. All Rights Reserved.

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

	bool ShouldLinkShaderObjects(FGraphicsPipelineStateInitializer::EPSOPrecacheCompileType PSOCompileType);

	// Per cache type toggle driven by r.Vulkan.ShaderObject.BinaryCache.Mode. Files of
	// disabled types are neither loaded nor deleted, switching modes keeps their data.
	bool IsCacheTypeEnabled(EVulkanShaderObjectCacheType CacheType) const;

	void InitAndLoad();

	// Autosaves dirty caches when the autosave interval has elapsed.
	void Tick();

	// Saves all dirty caches to disk.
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

	FString GetCacheFilename(EShaderFrequency Frequency, EVulkanShaderObjectCacheType CacheType) const;
	void PruneStaleCacheFiles();
	void LoadCacheFile(EShaderFrequency Frequency, EVulkanShaderObjectCacheType CacheType);
	void SaveCacheFile(EShaderFrequency Frequency, EVulkanShaderObjectCacheType CacheType);
	void EvictLeastRecentlyUsed();

	void ForEachCache(TFunction<void(EShaderFrequency, EVulkanShaderObjectCacheType, FCache&)>&& InFunction)
	{
		for (int32 FrequencyIndex = 0; FrequencyIndex < NumCachedFrequencies; ++FrequencyIndex)
		{
			for (int32 CacheTypeIndex = 0; CacheTypeIndex < NumCachedTypes; ++CacheTypeIndex)
			{
				InFunction((EShaderFrequency)FrequencyIndex, (EVulkanShaderObjectCacheType)CacheTypeIndex, Caches[FrequencyIndex][CacheTypeIndex]);
			}
		}
	}

	FVulkanDevice& Device;

	FCriticalSection AsyncTaskLock;
	TSet<TRefCountPtr<FVulkanShader>> AsyncTasks;

	FCriticalSection LinkingTaskCS;
	FGraphEventRef LastLinkedShaderTask;

	FCache Caches[NumCachedFrequencies][NumCachedTypes];
	std::atomic<uint64> TotalCacheSize{ 0 };
	const FString CacheFolder;
	FString BinaryCompatibilitySuffix;
	double LastSaveTime = 0.0;
	bool bCacheEnabled = false;
};
