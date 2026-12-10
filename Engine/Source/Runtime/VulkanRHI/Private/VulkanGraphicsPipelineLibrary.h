// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	VulkanGraphicsPipelineLibrary.h: VK_EXT_graphics_pipeline_library code paths,
	and the two disk caches that only exist for them: the VK_KHR_pipeline_binary
	cache and the VkPipelineCache one (both in VulkanGraphicsPipelineLibraryCache.cpp).
=============================================================================*/

#pragma once

#include "Async/TaskGraphFwd.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "HAL/Platform.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Crc.h"
#include "Templates/UniquePtr.h"
#include "VulkanThirdParty.h"

#include <atomic>

class FVulkanDevice;
class FVulkanComputePipelineState;
class FVulkanGraphicsPipelineState;
class FVulkanShader;
struct FLinkedGraphicsPipelineCreateInfo;

// Types of pipelines created by the graphics pipeline library code paths, each type is cached separately.
enum class EVulkanPipelineCacheType : uint8
{
	// VertexInput: there are only two created on startup, not worth caching
	PreRasterShaders,
	FragmentShader,
	// FragmentOutput: low counts and fast to create, will not be cached
	OptimizedPipeline,
	ComputePipeline,
	Count
};

// Values of r.Vulkan.GraphicPipelineLibrary.CacheMode, they select the types of pipelines that are cached.
enum class EVulkanPipelineCacheMode : uint8
{
	Disabled,               // Nothing is cached
	CacheAll,               // Cache everything: libraries, optimized pipelines and compute pipelines
	ShaderLibrariesOnly,    // Only cache the shader pipeline libraries
	OptimizedPipelinesOnly, // Only cache the complete pipelines: fully optimized graphics and compute
	Count
};

// Values of r.Vulkan.GraphicPipelineLibrary.CachePreference, the methods that can cache pipelines. A single one is used at a time.
enum class EVulkanPipelineCacheMethod : uint8
{
	None,           // Nothing is cached
	PipelineCache,  // VkPipelineCache objects, see FVulkanPipelineCacheManager
	PipelineBinary, // VK_KHR_pipeline_binary, see FVulkanPipelineBinaryCacheManager
	Count
};

// Name of the cache type, used in logs and as the prefix of its cache files.
const TCHAR* LexToString(EVulkanPipelineCacheType CacheType);

// Returns true if the cache mode (an EVulkanPipelineCacheMode value) selects this type of pipeline.
bool IsVulkanPipelineCacheTypeInMode(EVulkanPipelineCacheType CacheType, int32 CacheMode);

// Caching method the cvars ask for, None when the cache mode is disabled. FVulkanGraphicsPipelineLibraryManager
// uses PipelineCache in place of PipelineBinary on devices that can't use pipeline binaries.
EVulkanPipelineCacheMethod GetVulkanRequestedPipelineCacheMethod();

// Key the driver gives to a pipeline, or to one of the binaries of a pipeline.
struct FVulkanPipelineBinaryKey
{
	uint32 KeySize = 0;
	uint8 Key[VK_MAX_PIPELINE_BINARY_KEY_SIZE_KHR] = {};

	FVulkanPipelineBinaryKey() = default;
	FVulkanPipelineBinaryKey(const VkPipelineBinaryKeyKHR& InKey)
		: KeySize(FMath::Min<uint32>(InKey.keySize, VK_MAX_PIPELINE_BINARY_KEY_SIZE_KHR))
	{
		FMemory::Memcpy(Key, InKey.key, KeySize);
	}

	bool operator==(const FVulkanPipelineBinaryKey& Other) const
	{
		return (KeySize == Other.KeySize) && (FMemory::Memcmp(Key, Other.Key, KeySize) == 0);
	}

	friend uint32 GetTypeHash(const FVulkanPipelineBinaryKey& In)
	{
		return FCrc::MemCrc32(In.Key, In.KeySize);
	}
};

// Disk backed cache of VK_KHR_pipeline_binary blobs, owned by FVulkanGraphicsPipelineLibraryManager
// and only used for the pipelines it creates. It stays disabled unless InitAndLoad is called.
// Keeps one cache per library part plus one for link time optimized executable pipelines,
// with per-entry LRU tracking and a single global size budget that triggers eviction.
class FVulkanPipelineBinaryCacheManager
{
public:
	FVulkanPipelineBinaryCacheManager(FVulkanDevice& InDevice);

	// False when InitAndLoad was not called, or when pipeline binaries can't be used on the device.
	inline bool IsEnabled() const
	{
		return bEnabled;
	}

	// Per cache type toggle driven by the cache mode given to InitAndLoad. Files of
	// disabled types are neither loaded nor deleted, switching modes keeps their data.
	bool IsCacheTypeEnabled(EVulkanPipelineCacheType CacheType) const;

	// InCacheMode is an EVulkanPipelineCacheMode value, it selects the types of pipelines that are cached.
	void InitAndLoad(int32 InCacheMode);

	// Queries the key the driver gives to the pipeline. Must be called with the pristine create info,
	// before any capture or binary structs are chained in. Returns false if the driver could not provide a key.
	bool GetPipelineKey(const VkGraphicsPipelineCreateInfo& CreateInfo, FVulkanPipelineBinaryKey& OutPipelineKey) const;
	bool GetPipelineKey(const VkComputePipelineCreateInfo& CreateInfo, FVulkanPipelineBinaryKey& OutPipelineKey) const;

	// Creates the pipeline from the binaries stored for its key. Returns VK_NULL_HANDLE if there are none,
	// or if the driver rejected them: their entry is then removed so the pipeline can be captured again.
	VkPipeline FindPipeline(EVulkanPipelineCacheType CacheType, VkGraphicsPipelineCreateInfo& CreateInfo, const FVulkanPipelineBinaryKey& PipelineKey);
	VkPipeline FindPipeline(EVulkanPipelineCacheType CacheType, VkComputePipelineCreateInfo& CreateInfo, const FVulkanPipelineBinaryKey& PipelineKey);

	// Stores the binaries of a pipeline created with VK_PIPELINE_CREATE_2_CAPTURE_DATA_BIT_KHR,
	// then releases the data the pipeline captured for them.
	void CapturePipelineBinaries(EVulkanPipelineCacheType CacheType, const FVulkanPipelineBinaryKey& PipelineKey, VkPipeline Pipeline);

	// Autosaves dirty caches when the autosave interval has elapsed.
	void Tick();

	// Saves all dirty caches to disk.
	void Save();

private:
	struct FBinaryBlob
	{
		FVulkanPipelineBinaryKey BinaryKey;
		TArray<uint8> Data;
		uint32 NumReferences = 0;  // how many cache entries reference this blob, guarded by the owning cache's lock

		uint64 GetSize() const
		{
			return BinaryKey.KeySize + (uint64)Data.Num();
		}
	};

	struct FCacheEntry
	{
		TArray<FVulkanPipelineBinaryKey> ReferencedBinaries;
		std::atomic<uint64> LastUsedTicks{ 0 };
	};

	struct FCache
	{
		// Binary blobs are deduplicated between entries and freed when their last reference goes away
		TMap<FVulkanPipelineBinaryKey, TUniquePtr<FBinaryBlob>> Binaries;
		TMap<FVulkanPipelineBinaryKey, TUniquePtr<FCacheEntry>> Entries;
		FRWLock Lock;
		std::atomic<bool> bDirty{ false };
	};

	bool GetPipelineKeyInternal(const void* PipelineCreateInfo, FVulkanPipelineBinaryKey& OutPipelineKey) const;

	template <typename TPipelineCreateInfo>
	VkPipeline CreateFromBinaries(const FCache& Cache, const FCacheEntry& Entry, TPipelineCreateInfo& CreateInfo);
	template <typename TPipelineCreateInfo>
	VkPipeline FindPipelineInternal(EVulkanPipelineCacheType CacheType, TPipelineCreateInfo& CreateInfo, const FVulkanPipelineBinaryKey& PipelineKey);

	FString GetCacheFilename(EVulkanPipelineCacheType CacheType) const;
	void PruneStaleCacheFiles();
	void LoadCacheFile(EVulkanPipelineCacheType CacheType);
	void SaveCacheFile(EVulkanPipelineCacheType CacheType);
	void EvictLeastRecentlyUsed();
	void ReleaseBinaryReferences(FCache& Cache, const FCacheEntry& Entry);

	FVulkanDevice& Device;
	FCache Caches[(int32)EVulkanPipelineCacheType::Count];
	std::atomic<uint64> TotalCacheSize{ 0 };
	FVulkanPipelineBinaryKey GlobalKey;
	const FString CacheFolder;
	double LastSaveTime = 0.0;
	int32 CacheMode = (int32)EVulkanPipelineCacheMode::Disabled;
	bool bEnabled = false;
};

// Disk backed VkPipelineCache objects, owned by FVulkanGraphicsPipelineLibraryManager and only used for the
// pipelines it creates. It stays disabled unless InitAndLoad is called.
// Keeps one VkPipelineCache and one cache file per type of pipeline.
// The content of a VkPipelineCache belongs to the driver and its entries can't be evicted one by one,
// so cache files that outgrew the size budget are all discarded at startup.
class FVulkanPipelineCacheManager
{
public:
	FVulkanPipelineCacheManager(FVulkanDevice& InDevice);
	~FVulkanPipelineCacheManager();

	// True for the types of pipelines that have a VkPipelineCache: the ones selected by the cache mode given to InitAndLoad.
	// Files of disabled types are neither loaded nor deleted, switching modes keeps their data.
	bool IsCacheTypeEnabled(EVulkanPipelineCacheType CacheType) const
	{
		return Caches[(int32)CacheType].Handle != VK_NULL_HANDLE;
	}

	// CacheMode is an EVulkanPipelineCacheMode value, it selects the types of pipelines that are cached.
	void InitAndLoad(int32 CacheMode);

	// Returns the VkPipelineCache to create pipelines of this type with, VK_NULL_HANDLE when the type is not cached.
	VkPipelineCache GetPipelineCache(EVulkanPipelineCacheType CacheType) const
	{
		return Caches[(int32)CacheType].Handle;
	}

	// To call once a pipeline was created with the VkPipelineCache of this type, so that the cache
	// is checked for new data at the next save.
	void OnPipelineCreated(EVulkanPipelineCacheType CacheType);

	// When the autosave interval has elapsed, writes the caches that received pipelines from a background task.
	void Tick();

	// Saves the caches that received pipelines to disk synchronously, after waiting for any in-flight autosave.
	void Save();

private:
	struct FCache
	{
		// Only set by InitAndLoad, the driver synchronizes the pipeline creations and the data retrievals that use it
		VkPipelineCache Handle = VK_NULL_HANDLE;
		// Size of the cache data when it was last loaded or saved, saving is skipped while the driver still reports this size
		uint64 SavedDataSize = 0;
		std::atomic<bool> bDirty{ false };
	};

	FString GetCacheFilename(EVulkanPipelineCacheType CacheType) const;
	void PruneStaleCacheFiles();
	void DiscardCacheFilesOverBudget(uint32 EnabledCacheTypes);
	void LoadCacheFile(EVulkanPipelineCacheType CacheType);
	// Writes the data of the cache through a temp file if it changed, clearing its dirty flag. Safe to call off the RHI thread.
	void SaveCacheFile(EVulkanPipelineCacheType CacheType);
	void SaveDirtyCaches();

	FVulkanDevice& Device;
	FCache Caches[(int32)EVulkanPipelineCacheType::Count];
	const FString CacheFolder;

	FCriticalSection SaveCS;
	FGraphEventRef AutoSaveTask;
	double LastSaveTime = 0.0;

	bool bEnabled = false;
};

// Creates the pipeline libraries of the shaders and links them into the pipelines of the graphics PSOs.
// The pipelines created here can be cached to disk with a single method at a time, VK_KHR_pipeline_binary
// (FVulkanPipelineBinaryCacheManager) or VkPipelineCache objects (FVulkanPipelineCacheManager):
// see r.Vulkan.GraphicPipelineLibrary.CacheMode and r.Vulkan.GraphicPipelineLibrary.CachePreference.
class FVulkanGraphicsPipelineLibraryManager
{
public:
	FVulkanGraphicsPipelineLibraryManager(FVulkanDevice& InDevice);
	~FVulkanGraphicsPipelineLibraryManager();

	void InitAndLoad();

	VkPipeline LinkGraphicsPipeline(FVulkanGraphicsPipelineState& GraphicsPipelineState);
	VkPipeline CreatePreRasterShaderLibrary(FVulkanShader* Shader, VkShaderStageFlagBits StageFlag);
	VkPipeline CreatePixelShaderLibrary(FVulkanShader* PixelShader);

	// Compute pipelines of bindless shaders are created here so they go through the same caches as the libraries.
	VkPipeline CreateComputePipeline(FVulkanComputePipelineState& ComputePipelineState, VkComputePipelineCreateInfo& InCreateInfo);

	// Autosaves the dirty caches when their autosave interval has elapsed.
	void Tick();

	// Saves all dirty caches to disk.
	void Save();

private:
	VkPipeline CreateGraphicsPipelineLibrary(EVulkanPipelineCacheType CacheType, const VkGraphicsPipelineCreateInfo& InCreateInfo, FVulkanShader* Shader);
	void CreateSpecializedGraphicsPipelineLibrary(EVulkanPipelineCacheType CacheType, VkGraphicsPipelineCreateInfo& InCreateInfo, FVulkanShader* Shader);

	// Creates the pipeline through the cache used for its type, or without any cache when the type has none.
	template <typename TPipelineCreateInfo>
	VkPipeline FindOrCreatePipeline(EVulkanPipelineCacheType CacheType, TPipelineCreateInfo& CreateInfo, VkPipelineCreateFlags2CreateInfo& Flags2CreateInfo, TArrayView<FVulkanShader*> ShaderRefs);
	// Creates the pipeline with the VkPipelineCache of its type, without any cache when the type has none.
	template <typename TPipelineCreateInfo>
	VkPipeline CreatePipelineWithPipelineCache(EVulkanPipelineCacheType CacheType, TPipelineCreateInfo& CreateInfo, TArrayView<FVulkanShader*> ShaderRefs);
	// Creates the pipeline and stores its binaries in the pipeline binary cache.
	template <typename TPipelineCreateInfo>
	VkPipeline CreateAndCapturePipeline(EVulkanPipelineCacheType CacheType, const FVulkanPipelineBinaryKey& PipelineKey, TPipelineCreateInfo& CreateInfo, VkPipelineCreateFlags2CreateInfo& Flags2CreateInfo, TArrayView<FVulkanShader*> ShaderRefs);

	// Returns the optimized pipeline only if the driver can build it from the VkPipelineCache without compiling anything.
	VkPipeline FindOptimizedPipelineInPipelineCache(FLinkedGraphicsPipelineCreateInfo& CreateInfo);
	// PipelineKey is empty when the optimized pipeline is not stored in the pipeline binary cache.
	void DispatchReplacementTask(FVulkanGraphicsPipelineState& GraphicsPipelineState, const VkPipeline FastLinkedPipeline, const FVulkanPipelineBinaryKey& PipelineKey);

	// Add a crash context with shader hashes around the pipeline creation calls
	VkPipeline WrappedCreatePipeline(VkGraphicsPipelineCreateInfo& CreateInfo, VkPipelineCache PipelineCacheHandle, TArrayView<FVulkanShader*> ShaderRefs);
	VkPipeline WrappedCreatePipeline(VkComputePipelineCreateInfo& CreateInfo, VkPipelineCache PipelineCacheHandle, TArrayView<FVulkanShader*> ShaderRefs);

	FVulkanDevice& Device;
	TUniquePtr<FVulkanPipelineBinaryCacheManager> PipelineBinaryCacheManager;
	TUniquePtr<FVulkanPipelineCacheManager> PipelineCacheManager;
	int32 GraphicPipelineLibraryLinkingMode = 1;

	FCriticalSection PipelineTaskCS;
	FGraphEventRef LastOptimizedPipelineTask;

	// The primitive topology is a dynamic state of the vertex input libraries, but it has to stay in the topology class of the topology a
	// library was created with (VUID-vkCmdDraw-dynamicPrimitiveTopologyUnrestricted-07500): drivers specialize the shaders of the optimized
	// pipelines for that class. There is one library per class for vertex shaders, mesh shaders have no input topology.
	enum class ETopologyClass : uint8
	{
		Point,
		Line,
		Triangle,
		Count
	};

	void CreateVertexInputLibraries();
	VkPipeline GetVertexInputLibraryVS(VkPrimitiveTopology Topology) const;
	VkPipeline VertexInputPipelineLibrariesVS[(int32)ETopologyClass::Count] = {};
	VkPipeline VertexInputPipelineLibraryMS = VK_NULL_HANDLE;

	void CreateEmptyFragmentStageLibrary();
	VkPipeline EmptyFragmentStageLibrary = VK_NULL_HANDLE;

	VkPipeline FindOrCreateFragmentOutputStateLibrary(const FVulkanGraphicsPipelineState& GraphicsPipelineState);
	TMap<uint32, VkPipeline> FragmentOutputStatePipelineLibraries;
	FCriticalSection FragmentOutputStateCS;

	friend struct FLinkedGraphicsPipelineCreateInfo;
};
