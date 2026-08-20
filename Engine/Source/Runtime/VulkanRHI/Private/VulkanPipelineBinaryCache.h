// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	VulkanPipelineBinaryCache.h: VK_KHR_pipeline_binary based cache for the
	graphics pipeline library code paths.
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "VulkanThirdParty.h"

#include <atomic>

class FVulkanDevice;
class FVulkanComputePipelineState;
class FVulkanGraphicsPipelineState;
class FVulkanShader;

enum class EVulkanPipelineBinaryCacheType : uint8
{
	// VertexInput: there are only two created on startup, not worth caching
	PreRasterShaders,
	FragmentShader,
	// FragmentOutput: low counts and fast to create, will not be cached
	OptimizedPipeline,
	ComputePipeline,
	Count
};

enum class EVulkanPipelineBinaryCacheMode : uint8
{
	Disabled,               // Use graphics pipeline libraries without any caching
	CacheAll,               // Cache everything: libraries, optimized pipelines and compute pipelines
	ShaderLibrariesOnly,    // Only cache the shader pipeline libraries
	OptimizedPipelinesOnly, // Only cache the complete pipelines: fully optimized graphics and compute
	Count
};

// Disk backed cache of VK_KHR_pipeline_binary blobs for the graphics pipeline library paths.
// Keeps one cache per library part plus one for link time optimized executable pipelines,
// with per-entry LRU tracking and a single global size budget that triggers eviction.
class FVulkanPipelineBinaryCacheManager
{
public:
	FVulkanPipelineBinaryCacheManager(FVulkanDevice& InDevice);
	~FVulkanPipelineBinaryCacheManager();

	inline bool IsEnabled() const
	{
		return bEnabled;
	}

	// Per cache type toggle driven by r.Vulkan.PipelineBinaryCache.Mode. Files of
	// disabled types are neither loaded nor deleted, switching modes keeps their data.
	bool IsCacheTypeEnabled(EVulkanPipelineBinaryCacheType CacheType) const;

	void InitAndLoad();

	VkPipeline LinkComputePipeline(FVulkanComputePipelineState& ComputePipelineState, VkComputePipelineCreateInfo& InCreateInfo);
	VkPipeline LinkGraphicsPipeline(FVulkanGraphicsPipelineState& GraphicsPipelineState);
	VkPipeline CreatePreRasterShaderLibrary(FVulkanShader* Shader, VkShaderStageFlagBits StageFlag);
	VkPipeline CreatePixelShaderLibrary(FVulkanShader* PixelShader);

	// Autosaves dirty caches when the autosave interval has elapsed.
	void Tick();

	// Saves all dirty caches to disk.
	void Save();

private:
	struct FPipelineKey
	{
		uint32 KeySize = 0;
		uint8 Key[VK_MAX_PIPELINE_BINARY_KEY_SIZE_KHR] = {};

		FPipelineKey() = default;
		FPipelineKey(const VkPipelineBinaryKeyKHR& InKey)
			: KeySize(FMath::Min<uint32>(InKey.keySize, VK_MAX_PIPELINE_BINARY_KEY_SIZE_KHR))
		{
			FMemory::Memcpy(Key, InKey.key, KeySize);
		}

		bool operator==(const FPipelineKey& Other) const
		{
			return (KeySize == Other.KeySize) && (FMemory::Memcmp(Key, Other.Key, KeySize) == 0);
		}

		friend uint32 GetTypeHash(const FPipelineKey& In)
		{
			return FCrc::MemCrc32(In.Key, In.KeySize);
		}
	};

	struct FBinaryBlob
	{
		FPipelineKey BinaryKey;
		TArray<uint8> Data;
		uint32 NumReferences = 0;  // how many cache entries reference this blob, guarded by the owning cache's lock

		uint64 GetSize() const
		{
			return BinaryKey.KeySize + (uint64)Data.Num();
		}
	};

	struct FCacheEntry
	{
		TArray<FPipelineKey> ReferencedBinaries;
		std::atomic<uint64> LastUsedTicks{ 0 };
	};

	struct FCache
	{
		// Binary blobs are deduplicated between entries and freed when their last reference goes away
		TMap<FPipelineKey, TUniquePtr<FBinaryBlob>> Binaries;
		TMap<FPipelineKey, TUniquePtr<FCacheEntry>> Entries;
		FRWLock Lock;
		std::atomic<bool> bDirty{ false };
	};

	VkPipeline CreateGraphicsPipelineLibrary(EVulkanPipelineBinaryCacheType CacheType, const VkGraphicsPipelineCreateInfo& InCreateInfo, FVulkanShader* Shader);
	void CreateSpecializedGraphicsPipelineLibrary(EVulkanPipelineBinaryCacheType CacheType, VkGraphicsPipelineCreateInfo& InCreateInfo, FVulkanShader* Shader);

	template <typename TPipelineCreateInfo>
	VkPipeline CreateFromBinaries(const FCache& Cache, const FCacheEntry& Entry, TPipelineCreateInfo& CreateInfo, TArrayView<FVulkanShader*> ShaderRefs);
	template <typename TPipelineCreateInfo>
	VkPipeline CreateAndCapture(FCache& Cache, const FPipelineKey& PipelineKey, TPipelineCreateInfo& CreateInfo, VkPipelineCreateFlags2CreateInfo& Flags2CreateInfo, TArrayView<FVulkanShader*> ShaderRefs);
	template <typename TPipelineCreateInfo>
	VkPipeline FindPipeline(EVulkanPipelineBinaryCacheType CacheType, TPipelineCreateInfo& CreateInfo, const FPipelineKey& PipelineKey, TArrayView<FVulkanShader*> ShaderRefs);
	void DispatchReplacementTask(FVulkanGraphicsPipelineState& GraphicsPipelineState, const VkPipeline FastLinkedPipeline, const FPipelineKey& PipelineKey);

	// Add a crash context with shader hashes around the pipeline creation calls
	VkPipeline WrappedCreateGraphicsPipelines(VkGraphicsPipelineCreateInfo& CreateInfo, TArrayView<FVulkanShader*> ShaderRefs);
	VkPipeline WrappedCreateComputePipelines(VkComputePipelineCreateInfo& CreateInfo, TArrayView<FVulkanShader*> ShaderRefs);

	FString GetCacheFilename(EVulkanPipelineBinaryCacheType CacheType) const;
	void PruneStaleCacheFiles();
	void LoadCacheFile(EVulkanPipelineBinaryCacheType CacheType);
	void SaveCacheFile(EVulkanPipelineBinaryCacheType CacheType);
	void EvictLeastRecentlyUsed();
	void ReleaseBinaryReferences(FCache& Cache, const FCacheEntry& Entry);

	FVulkanDevice& Device;
	FCache Caches[(int32)EVulkanPipelineBinaryCacheType::Count];
	std::atomic<uint64> TotalCacheSize{ 0 };
	FPipelineKey GlobalKey;
	const FString CacheFolder;
	double LastSaveTime = 0.0;
	bool bEnabled = false;
	int32 GraphicPipelineLibraryLinkingMode = 1;

	FCriticalSection PipelineTaskCS;
	FGraphEventRef LastOptimizedPipelineTask;

	void CreateVertexInputLibraries();
	VkPipeline VertexInputPipelineLibraryVS = VK_NULL_HANDLE;
	VkPipeline VertexInputPipelineLibraryMS = VK_NULL_HANDLE;

	void CreateEmptyFragmentStageLibrary();
	VkPipeline EmptyFragmentStageLibrary = VK_NULL_HANDLE;

	VkPipeline FindOrCreateFragmentOutputStateLibrary(const FVulkanGraphicsPipelineState& GraphicsPipelineState);
	TMap<uint32, VkPipeline> FragmentOutputStatePipelineLibraries;
	FCriticalSection FragmentOutputStateCS;

	friend struct FLinkedGraphicsPipelineCreateInfo;
};
