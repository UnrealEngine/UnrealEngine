// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	VulkanPipeline.h: Private Vulkan RHI definitions.
=============================================================================*/

#pragma once

#include "VulkanResources.h"
#include "VulkanShaderResources.h"
#include "VulkanDescriptorSets.h"
#include "VulkanBindlessDescriptorManager.h"
#include "ShaderPipelineCache.h"
#include "Templates/RefCounting.h"


#define VULKAN_PSO_CACHE_DEBUG 0
#define VULKAN_USE_SHADERKEYS 1
class FVulkanDevice;
class FVulkanComputePipelineState;
class FVulkanGraphicsPipelineState;

using FVulkanGraphicsPipelineStateLRU = TDoubleLinkedList<FVulkanGraphicsPipelineState*>;
using FVulkanGraphicsPipelineStateLRUNode = FVulkanGraphicsPipelineStateLRU::TDoubleLinkedListNode;

class FVulkanPSOKey : public TDataKey<FVulkanPSOKey, true> {};

template <typename TVulkanShader>
static inline uint64 GetShaderKey(FRHIGraphicsShader* ShaderType)
{
	TVulkanShader* VulkanShader = static_cast<TVulkanShader*>(ShaderType);
	FVulkanShader* BaseVulkanShader = static_cast<FVulkanShader*>(VulkanShader);
	return BaseVulkanShader ? BaseVulkanShader->GetShaderKey() : 0;
}

void GetVulkanGfxShaders(const FBoundShaderStateInput& BSI, FVulkanShader* OutShaders[ShaderStage::NumGraphicsStages]);
void GetVulkanGfxShaders(FVulkanDevice* Device, const FVulkanGraphicsPipelineState& GfxPipelineState, FVulkanShader* OutShaders[ShaderStage::NumGraphicsStages]);

static constexpr uint32 GMaxNumSpecializationConstants = 32;

// Identity mapping of the first GMaxNumSpecializationConstants constant ids, shared by every VkSpecializationInfo.
extern const TStaticArray<VkSpecializationMapEntry, GMaxNumSpecializationConstants> GSpecializationMapEntries;


struct FVulkanShaderHashes
{
	uint32 Hash;
	FShaderHash Stages[ShaderStage::MaxNumStages];

	FVulkanShaderHashes();
	FVulkanShaderHashes(const FGraphicsPipelineStateInitializer& PSOInitializer);

	friend inline uint32 GetTypeHash(const FVulkanShaderHashes& Hashes)
	{
		return Hashes.Hash;
	}

	inline void Finalize()
	{
		Hash = FCrc::MemCrc32(Stages, sizeof(Stages));
	}

	friend inline bool operator == (const FVulkanShaderHashes& A, const FVulkanShaderHashes& B)
	{
		for (int32 Index = 0; Index < ShaderStage::MaxNumStages; ++Index)
		{
			if (A.Stages[Index] != B.Stages[Index])
			{
				return false;
			}
		}

		return true;
	}
};

struct FVulkanPipelineSize
{
	//TODO: increase hash to 12 bytes to reduce collisions
	uint64 ShaderHash;
	uint32 PipelineSize;

	FVulkanPipelineSize()
		:ShaderHash(0), PipelineSize(0)
	{
	}
};

struct FDescriptorSetLayoutBinding
{
	uint32 Binding;
	uint8 DescriptorType;
	uint8 StageFlags;

	void ReadFrom(const VkDescriptorSetLayoutBinding& InState);
	void WriteInto(VkDescriptorSetLayoutBinding& OutState) const;

	bool operator==(const FDescriptorSetLayoutBinding& In) const
	{
		return  Binding == In.Binding &&
			DescriptorType == In.DescriptorType &&
			StageFlags == In.StageFlags;
	}
};




struct FGfxPipelineDesc
{
	FVulkanPSOKey CreateKey2() const;

	uint16 RasterizationSamples;
	uint32 Topology;
	struct FBlendAttachment
	{
		bool bBlend;
		uint8 ColorBlendOp;
		uint8 SrcColorBlendFactor;
		uint8 DstColorBlendFactor;
		uint8 AlphaBlendOp;
		uint8 SrcAlphaBlendFactor;
		uint8 DstAlphaBlendFactor;
		uint8 ColorWriteMask;

		void ReadFrom(const VkPipelineColorBlendAttachmentState& InState);
		void WriteInto(VkPipelineColorBlendAttachmentState& OutState) const;

		bool operator==(const FBlendAttachment& In) const
		{
			return bBlend == In.bBlend &&
				ColorBlendOp == In.ColorBlendOp &&
				SrcColorBlendFactor == In.SrcColorBlendFactor &&
				DstColorBlendFactor == In.DstColorBlendFactor &&
				AlphaBlendOp == In.AlphaBlendOp &&
				SrcAlphaBlendFactor == In.SrcAlphaBlendFactor &&
				DstAlphaBlendFactor == In.DstAlphaBlendFactor &&
				ColorWriteMask == In.ColorWriteMask;
		}
	};
	TArray<FBlendAttachment> ColorAttachmentStates;

	TArray<TArray<FDescriptorSetLayoutBinding>> DescriptorSetLayoutBindings;
	void WriteInto(TArray<VkDescriptorSetLayoutCreateInfo>& OutDescriptorSets, TArray<VkDescriptorSetLayoutBinding>& OutBindings) const;

	struct FVertexBinding
	{
		uint32 Stride;
		uint16 Binding;
		uint16 InputRate;

		void ReadFrom(const VkVertexInputBindingDescription& InState);
		void WriteInto(VkVertexInputBindingDescription& OutState) const;
		void WriteInto(VkVertexInputBindingDescription2EXT& OutState) const;

		bool operator==(const FVertexBinding& In) const
		{
			return Stride == In.Stride &&
				Binding == In.Binding &&
				InputRate == In.InputRate;
		}
	};
	TArray<FVertexBinding> VertexBindings;
	struct FVertexAttribute
	{
		uint32 Location;
		uint32 Binding;
		uint32 Format;
		uint32 Offset;

		void ReadFrom(const VkVertexInputAttributeDescription& InState);
		void WriteInto(VkVertexInputAttributeDescription& OutState) const;
		void WriteInto(VkVertexInputAttributeDescription2EXT& OutState) const;

		bool operator==(const FVertexAttribute& In) const
		{
			return Location == In.Location &&
				Binding == In.Binding &&
				Format == In.Format &&
				Offset == In.Offset;
		}
	};
	TArray<FVertexAttribute> VertexAttributes;
	// Stream indices of the compacted vertex bindings (BindingToStream), so declarations that differ only in stream layout get distinct PSOs
	uint32 VertexStreamMask = 0;

	struct FRasterizer
	{
		uint8 PolygonMode;
		uint8 CullMode;
		float DepthBiasSlopeScale;
		float DepthBiasConstantFactor;

		void ReadFrom(const VkPipelineRasterizationStateCreateInfo& InState);
		void WriteInto(VkPipelineRasterizationStateCreateInfo& OutState) const;

		bool operator==(const FRasterizer& In) const
		{
			return PolygonMode == In.PolygonMode &&
				CullMode == In.CullMode &&
				DepthBiasSlopeScale == In.DepthBiasSlopeScale &&
				DepthBiasConstantFactor == In.DepthBiasConstantFactor;
		}
	};
	FRasterizer Rasterizer;

	struct FDepthStencil
	{
		uint8 DepthCompareOp;
		bool bDepthTestEnable;
		bool bDepthWriteEnable;
		bool bStencilTestEnable;
		bool bDepthBoundsTestEnable;
		uint8 FrontFailOp;
		uint8 FrontPassOp;
		uint8 FrontDepthFailOp;
		uint8 FrontCompareOp;
		uint32 FrontCompareMask;
		uint32 FrontWriteMask;
		uint32 FrontReference;
		uint8 BackFailOp;
		uint8 BackPassOp;
		uint8 BackDepthFailOp;
		uint8 BackCompareOp;
		uint32 BackCompareMask;
		uint32 BackWriteMask;
		uint32 BackReference;

		void ReadFrom(const VkPipelineDepthStencilStateCreateInfo& InState);
		void WriteInto(VkPipelineDepthStencilStateCreateInfo& OutState) const;

		bool operator==(const FDepthStencil& In) const
		{
			return DepthCompareOp == In.DepthCompareOp &&
				bDepthTestEnable == In.bDepthTestEnable &&
				bDepthWriteEnable == In.bDepthWriteEnable &&
				bDepthBoundsTestEnable == In.bDepthBoundsTestEnable &&
				bStencilTestEnable == In.bStencilTestEnable &&
				FrontFailOp == In.FrontFailOp &&
				FrontPassOp == In.FrontPassOp &&
				FrontDepthFailOp == In.FrontDepthFailOp &&
				FrontCompareOp == In.FrontCompareOp &&
				FrontCompareMask == In.FrontCompareMask &&
				FrontWriteMask == In.FrontWriteMask &&
				FrontReference == In.FrontReference &&
				BackFailOp == In.BackFailOp &&
				BackPassOp == In.BackPassOp &&
				BackDepthFailOp == In.BackDepthFailOp &&
				BackCompareOp == In.BackCompareOp &&
				BackCompareMask == In.BackCompareMask &&
				BackWriteMask == In.BackWriteMask &&
				BackReference == In.BackReference;
		}
	};
	FDepthStencil DepthStencil;

#if VULKAN_USE_SHADERKEYS
	uint64 ShaderKeys[ShaderStage::NumGraphicsStages];
	uint64 ShaderKeyShared;
#else
	FVulkanShaderHashes ShaderHashes;
#endif
	uint64 SpecializationKey;

	struct FRenderTargets
	{
		struct FAttachmentRef
		{
			uint32 Attachment;
			uint64 Layout;

			void ReadFrom(const VkAttachmentReference& InState);
			void WriteInto(VkAttachmentReference& OutState) const;
			bool operator == (const FAttachmentRef& In) const
			{
				return Attachment == In.Attachment && Layout == In.Layout;
			}
		};

		struct FStencilAttachmentRef
		{
			uint64 Layout;

			void ReadFrom(const VkAttachmentReferenceStencilLayout& InState);
			void WriteInto(VkAttachmentReferenceStencilLayout& OutState) const;
			bool operator == (const FStencilAttachmentRef& In) const
			{
				return Layout == In.Layout;
			}
		};

		TArray<FAttachmentRef> ColorAttachments;
		TArray<FAttachmentRef> ResolveAttachments;
		FAttachmentRef Depth;
		FStencilAttachmentRef Stencil;
		FAttachmentRef FragmentDensity;

		struct FAttachmentDesc
		{
			uint32 Format;
			uint8 Flags;
			uint8 Samples;
			uint8 LoadOp;
			uint8 StoreOp;
			uint8 StencilLoadOp;
			uint8 StencilStoreOp;
			uint64 InitialLayout;
			uint64 FinalLayout;

			bool operator==(const FAttachmentDesc& In) const
			{
				return Format == In.Format &&
					Flags == In.Flags &&
					Samples == In.Samples &&
					LoadOp == In.LoadOp &&
					StoreOp == In.StoreOp &&
					StencilLoadOp == In.StencilLoadOp &&
					StencilStoreOp == In.StencilStoreOp &&
					InitialLayout == In.InitialLayout &&
					FinalLayout == In.FinalLayout;
			}

			void ReadFrom(const VkAttachmentDescription &InState);
			void WriteInto(VkAttachmentDescription& OutState) const;
		};

		struct FStencilAttachmentDesc
		{
			uint64 InitialLayout;
			uint64 FinalLayout;

			bool operator==(const FStencilAttachmentDesc& In) const
			{
				return InitialLayout == In.InitialLayout &&
					FinalLayout == In.FinalLayout;
			}

			void ReadFrom(const VkAttachmentDescriptionStencilLayout& InState);
			void WriteInto(VkAttachmentDescriptionStencilLayout& OutState) const;
		};

		TArray<FAttachmentDesc> Descriptions;
		FStencilAttachmentDesc StencilDescription;

		uint8 NumAttachments;
		uint8 NumColorAttachments;
		uint8 bHasDepthStencil;
		uint8 bHasResolveAttachments;
		uint8 bHasDepthStencilResolve;
		uint8 bHasFragmentDensityAttachment;
		uint8 NumUsedClearValues;
		uint32 RenderPassCompatibleHash;
		FVector Extent3D;

		void ReadFrom(const FVulkanRenderTargetLayout &InState);
		void WriteInto(FVulkanRenderTargetLayout& OutState) const;

		bool operator==(const FRenderTargets& In) const
		{
			return ColorAttachments == In.ColorAttachments &&
				ResolveAttachments == In.ResolveAttachments &&
				Depth == In.Depth &&
				Stencil == In.Stencil &&
				FragmentDensity == In.FragmentDensity &&
				Descriptions == In.Descriptions &&
				StencilDescription == In.StencilDescription &&
				NumAttachments == In.NumAttachments &&
				NumColorAttachments == In.NumColorAttachments &&
				bHasDepthStencil == In.bHasDepthStencil &&
				bHasResolveAttachments == In.bHasResolveAttachments &&
				bHasDepthStencilResolve == In.bHasDepthStencilResolve &&
				bHasFragmentDensityAttachment == In.bHasFragmentDensityAttachment &&
				NumUsedClearValues == In.NumUsedClearValues &&
				RenderPassCompatibleHash == In.RenderPassCompatibleHash &&
				Extent3D == In.Extent3D;
		}
	};
	FRenderTargets RenderTargets;

	uint8 SubpassIndex;

	uint8 UseAlphaToCoverage;

	EVRSShadingRate ShadingRate = EVRSShadingRate::VRSSR_1x1;
	EVRSRateCombiner Combiner = EVRSRateCombiner::VRSRB_Passthrough;

	bool operator==(const FGfxPipelineDesc& In) const
	{
		if (RasterizationSamples != In.RasterizationSamples)
		{
			return false;
		}

		if (Topology != In.Topology)
		{
			return false;
		}

		if (ColorAttachmentStates != In.ColorAttachmentStates)
		{
			return false;
		}

		if (DescriptorSetLayoutBindings != In.DescriptorSetLayoutBindings)
		{
			return false;
		}

		if (!(Rasterizer == In.Rasterizer))
		{
			return false;
		}

		if (!(DepthStencil == In.DepthStencil))
		{
			return false;
		}

		if (!(SubpassIndex == In.SubpassIndex))
		{
			return false;
		}

		if (!(UseAlphaToCoverage == In.UseAlphaToCoverage))
		{
			return false;
		}
#if 0 == VULKAN_USE_SHADERKEYS
		if (!(ShaderHashes == In.ShaderHashes))
		{
			return false;
		}
#else
		if (0 != FMemory::Memcmp(ShaderKeys, In.ShaderKeys, sizeof(ShaderKeys)))
		{
			return false;
		}
#endif

		if (SpecializationKey != In.SpecializationKey)
		{
			return false;
		}

		if (!(RenderTargets == In.RenderTargets))
		{
			return false;
		}

		if (VertexBindings != In.VertexBindings)
		{
			return false;
		}

		if (VertexAttributes != In.VertexAttributes)
		{
			return false;
		}

		if (VertexStreamMask != In.VertexStreamMask)
		{
			return false;
		}

		if (ShadingRate != In.ShadingRate)
		{
			return false;
		}
		
		if (Combiner != In.Combiner)
		{
			return false;
		}

		return true;
	}
};


class FVulkanPipelineStateCacheManager
{
public:

	// Array of potential cache locations; first entries have highest priority. Only one cache file is loaded. If unsuccessful, tries next entry in the array.
	void InitAndLoad(const TArray<FString>& CacheFilenames);
	void Save(const FString& CacheFilename);

	FVulkanPipelineStateCacheManager(FVulkanDevice* InParent);
	~FVulkanPipelineStateCacheManager();

	void RebuildCache();

	FComputePipelineStateRHIRef GetOrCreateComputePipeline(const FComputePipelineStateInitializer& Initializer);

	// Called by the RHI wrappers when they drop their reference to a cached pipeline state.
	// Takes the caller's reference so the state can only be destroyed once the caller releases it, outside the cache lock.
	void ReleaseGraphicsPipelineStateWrapper(const TRefCountPtr<FVulkanGraphicsPipelineState>& PipelineState);
	void ReleaseComputePipelineStateWrapper(const TRefCountPtr<FVulkanComputePipelineState>& PipelineState);

	VkResult CreateRayTracingPipeline(const VkRayTracingPipelineCreateInfoKHR& CreateInfo, bool bIsPartial, VkPipeline& OutPipeline);

	static void FillDynamicRenderingCreateInfo(
		const FGfxPipelineDesc::FRenderTargets& InRenderTargets,
		VkPipelineRenderingCreateInfo& OutPipelineRenderingCreateInfo,
		TStaticArray<VkFormat, MaxSimultaneousRenderTargets>& OutColorAttachmentFormats);

private:
	class FPipelineCache;

	/** Delegate handlers to track the ShaderPipelineCache precompile. */
	void OnShaderPipelineCacheOpened(FString const& Name, EShaderPlatform Platform, uint32 Count, const FGuid& VersionGuid, FShaderPipelineCache::FShaderCachePrecompileContext& ShaderCachePrecompileContext);
	void OnShaderPipelineCachePrecompilationComplete(uint32 Count, double Seconds, const FShaderPipelineCache::FShaderCachePrecompileContext& ShaderCachePrecompileContext);

	void CreateGfxEntry(const FGraphicsPipelineStateInitializer& PSOInitializer, FVulkanDescriptorSetsLayoutInfo& DescriptorSetLayoutInfo, FGfxPipelineDesc* Desc);
	bool Load(const TArray<FString>& CacheFilenames, FPipelineCache& Cache);
	void SavePSOCache(const FString& CacheFilename, FPipelineCache& Cache);
	void DestroyCache();

	FGraphicsPipelineStateRHIRef RHICreateGraphicsPipelineState(const FGraphicsPipelineStateInitializer& Initializer);
	FComputePipelineStateRHIRef RHICreateComputePipelineState(const FComputePipelineStateInitializer& Initializer);
	bool CreateGfxPipelineFromEntry(FVulkanGraphicsPipelineState* PSO, FVulkanShader* Shaders[ShaderStage::NumGraphicsStages], FGraphicsPipelineStateInitializer::EPSOPrecacheCompileType PSOCompileType);
	bool CreateGfxPipelineFromLibrary(FVulkanGraphicsPipelineState& GraphicsPipelineState, FGraphicsPipelineStateInitializer::EPSOPrecacheCompileType PSOCompileType);

	VkResult CreateVKPipeline(FVulkanGraphicsPipelineState* PSO, FVulkanShader* Shaders[ShaderStage::NumGraphicsStages], const VkGraphicsPipelineCreateInfo& PipelineInfo, FGraphicsPipelineStateInitializer::EPSOPrecacheCompileType PSOCompileType);

	FVulkanLayout* FindOrAddLayout(const FVulkanDescriptorSetsLayoutInfo& DescriptorSetLayoutInfo, bool bGfxLayout, bool bUsesBindless);
	FVulkanComputePipelineState* CreateComputePipeline(const FComputePipelineStateInitializer& Initializer);

	/** LRU Related functions */
	void TickLRU();
	bool LRUEvictImmediately();
	void LRUTrim(uint32 nSpaceNeeded);
	void LRUAdd(FVulkanGraphicsPipelineState* PSO);
	void LRUTouch(FVulkanGraphicsPipelineState* PSO);
	bool LRUEvictOne(bool bOnlyOld = false);
	void LRURemoveAll();
	void LRUDump();
	void LRUDebugEvictAll(); //evict all that are safe to evict without stalling..
	void LRURemove(FVulkanGraphicsPipelineState* PSO);
	void LRUCheckNotInside(FVulkanGraphicsPipelineState* PSO);


	FVulkanDevice* Device;
	bool bEvictImmediately;
	FString CompiledPSOCacheTopFolderPath;
	FString CompiledPSOCacheFolderName;
	FDelegateHandle OnShaderPipelineCacheOpenedDelegate;
	FDelegateHandle OnShaderPipelineCachePrecompilationCompleteDelegate;


	FRWLock ComputePipelineLock;
	TMap<uint64, TRefCountPtr<FVulkanComputePipelineState>> ComputePipelineEntries;

	template<typename TType>
	class FScopedRWAccessor
	{
		bool bWriteAccess;
		TType& ProtectedObj;
		FRWLock& RWLock;
	public:
		FScopedRWAccessor(bool bWriteAccessIn, TType& ProtectedObjIn, FRWLock& RWLockIn) : bWriteAccess(bWriteAccessIn), ProtectedObj(ProtectedObjIn), RWLock(RWLockIn) { bWriteAccess ? RWLock.WriteLock() : RWLock.ReadLock(); }
		~FScopedRWAccessor() { bWriteAccess ? RWLock.WriteUnlock() : RWLock.ReadUnlock(); }
		TType& Get() { return ProtectedObj; }
	};

	using FScopedPipelineCache = FScopedRWAccessor<VkPipelineCache>;

	enum class EPipelineCacheAccess : uint8
	{
		Shared,			// 'read' access, or for use when the API does its own synchronization.
		Exclusive		// 'write' access, excludes all other usage for the duration. 
	};
	class FPipelineCache
	{
		VkPipelineCache PipelineCache = VK_NULL_HANDLE;
		FRWLock PipelineCacheLock;
	public:
		FScopedPipelineCache Get(EPipelineCacheAccess PipelineAccessType) { return FScopedPipelineCache(PipelineAccessType == EPipelineCacheAccess::Exclusive, PipelineCache, PipelineCacheLock); }
	};
	FPipelineCache GlobalPSOCache;		// contains all PSO caches opened during the program run as well as PSO objects created on the fly

	FPipelineCache CurrentPrecompilingPSOCache;
	// if true, we will link to the PSOFC, loading later, when we have that guid and only if the guid matches, saving only if there is no match, and only saving after the PSOFC is done.
	bool bPrecompilingCacheLoadedFromFile;
	FGuid CurrentPrecompilingPSOCacheGuid;

	TSet<FGuid> CompiledPSOCaches;

	FCriticalSection LayoutMapCS;
	TMap<FVulkanDescriptorSetsLayoutInfo, FVulkanLayout*> LayoutMap;
	FVulkanDescriptorSetLayoutMap DSetLayoutMap;


	FCriticalSection GraphicsPSOLockedCS;
	TMap<FVulkanPSOKey, TRefCountPtr<FVulkanGraphicsPipelineState>> GraphicsPSOLockedMap;

	
	FCriticalSection LRUCS;
	FVulkanGraphicsPipelineStateLRU LRU;
	uint32 LRUUsedPipelineSize = 0;
	uint32 LRUUsedPipelineCount = 0;
	uint32 LRUUsedPipelineMax = 0;
	TMap<uint64, FVulkanPipelineSize> LRU2SizeList;	// key: Shader hash (FShaderHash), value: pipeline size
	bool bUseLRU = true;
	friend class FVulkanDynamicRHI;
	friend class FVulkanCommandListContext;
	friend class FVulkanGraphicsPipelineState;

	struct FVulkanLRUCacheFile
	{
		enum
		{
			LRU_CACHE_VERSION = 2,
		};
		struct FFileHeader
		{
			int32 Version = -1;
			int32 SizeOfPipelineSizes = -1;
		} Header;

		TArray<FVulkanPipelineSize> PipelineSizes;

		void Save(FArchive& Ar);
		bool Load(FArchive& Ar);
	};
};

struct VulkanResourceFrameCounter
{
	void Set(uint32_t Frame) const
	{
		LastUsedFrame.store(Frame, std::memory_order::relaxed);
	}
	
	uint32 Get() const
	{
		return LastUsedFrame.load(std::memory_order::relaxed);
	}

	// Note that the frame counter may be updated from any number of threads, and is not entirely synchronized
	mutable std::atomic<uint32> LastUsedFrame{0};
};

// Common pipeline class
template <uint32 NumPipelineStages>
class FVulkanCommonPipelineState : public FRefCountedObject
{
public:
	virtual ~FVulkanCommonPipelineState()
	{
		DeleteVkPipeline(false);
	}

	constexpr uint32 GetNumStages() const
	{
		return NumPipelineStages;
	}

	VkPipeline GetHandle() const
	{
		return PipelineHandle.load(std::memory_order_relaxed);
	}

	const FVulkanLayout& GetLayout() const
	{
		return *Layout;
	}

	bool UsesBindless() const
	{
		return bUsesBindless;
	}

	// Bindless pipeline on a device whose bindless uses descriptor heaps, its bindings go through FVulkanHeapStageBindings
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	bool UsesHeapBindings() const
	{
		return bUsesBindless && Device.GetBindlessDescriptorManager()->UseDescriptorHeaps();
	}
#else
	constexpr bool UsesHeapBindings() const
	{
		return false;
	}
#endif

	FVulkanDevice& GetDevice() const
	{
		return Device;
	}

	TConstArrayView<uint64> GetShaderKeys() const
	{
		return MakeConstArrayView(ShaderKeys);
	}

	uint64 GetShaderKey(uint32 StageIndex) const
	{
		check(StageIndex < NumPipelineStages);
		return ShaderKeys[StageIndex];
	}

	const FVulkanShader* GetVulkanShader(EShaderFrequency Frequency) const
	{
		const ShaderStage::EStage Stage = ShaderStage::GetStageForFrequency(Frequency);
		check(Stage < NumPipelineStages);
		return VulkanShaders[Stage];
	}

	TStaticArray<FVulkanShader*, NumPipelineStages> GetShaderArray() const
	{
		TStaticArray<FVulkanShader*, NumPipelineStages> TempArray;
		for (int32 ShaderIndex = 0; ShaderIndex < NumPipelineStages; ++ShaderIndex)
		{
			TempArray[ShaderIndex] = VulkanShaders[ShaderIndex];
		}
		return TempArray;
	}

	const FSpecializationContainerType& GetStageSpecializationConstants(uint32 StageIndex) const
	{
		check(StageIndex < NumPipelineStages);
		return SpecializationConstants[StageIndex];
	}

	// Selects the stage's shader object, FVulkanShader::GUnspecializedHash without specialization constants
	uint32 GetStageSpecializationHash(uint32 StageIndex) const
	{
		const FSpecializationContainerType& StageSpecializationConstants = GetStageSpecializationConstants(StageIndex);
		if (StageSpecializationConstants.Num() == 0)
		{
			return FVulkanShader::GUnspecializedHash;
		}

		const uint32 SpecializationHash = GetArrayHash(StageSpecializationConstants.GetData(), StageSpecializationConstants.Num());
		checkfSlow(SpecializationHash != FVulkanShader::GUnspecializedHash, TEXT("Specialization hash collision with GUnspecializedHash!"));
		return SpecializationHash;
	}

	FVulkanShader* GetStageShader(uint32 StageIndex) const
	{
		check(StageIndex < NumPipelineStages);
		return VulkanShaders[StageIndex];
	}

	void DeleteVkPipeline(bool ImmediateDestroy)
	{
		VkPipeline CurrentPipeline = PipelineHandle.exchange(VK_NULL_HANDLE);
		if (CurrentPipeline != VK_NULL_HANDLE)
		{
			if (ImmediateDestroy)
			{
				VulkanRHI::vkDestroyPipeline(Device.GetHandle(), CurrentPipeline, VULKAN_CPU_ALLOCATOR);
			}
			else
			{
				Device.GetDeferredDeletionQueue().EnqueueResource(FVulkanDeferredDeletionQueue::EType::Pipeline, CurrentPipeline);
			}
		}
	}

	VulkanResourceFrameCounter FrameCounter;
	
protected:
	explicit FVulkanCommonPipelineState(FVulkanDevice& InDevice)
		: Device(InDevice)
	{
	}

	FVulkanCommonPipelineState(FVulkanDevice& InDevice, FVulkanShader* InShader, const FSpecializationContainerType& InSpecializationConstants)
		: Device(InDevice)
		, bUsesBindless(InShader->UsesBindless())
	{
		static_assert(NumPipelineStages == 1, "Single shader constructor is only valid for single stage pipelines.");
		check(InShader);
		ShaderKeys[0] = InShader->GetShaderKey();
		VulkanShaders[0] = InShader;
		SpecializationConstants[0] = InSpecializationConstants;
	}

	FVulkanDevice& Device;
	bool bUsesBindless = false;
	std::atomic<VkPipeline> PipelineHandle = VK_NULL_HANDLE;
	FVulkanLayout* Layout = nullptr; // owned by FVulkanPipelineStateCacheManager, do not delete

	uint64 ShaderKeys[NumPipelineStages] = {};
	TRefCountPtr<FVulkanShader> VulkanShaders[NumPipelineStages];
	FSpecializationContainerType SpecializationConstants[NumPipelineStages];

	// Number of RHI wrappers referencing this state, the cache entry is dropped when it reaches zero.
	// Only modified while holding the lock
	std::atomic<int32> NumWrappers = 0;

	// Set when the cache drops this state while wrappers still reference it (RebuildCache).
	// Only modified while holding the lock
	bool bEvictedFromCache = false;

	friend class FVulkanPipelineStateCacheManager;
	friend class FVulkanGraphicsPipelineState;
	friend class FVulkanComputePipelineDescriptorState;
	friend class FVulkanWrappedGraphicsPipelineState;
	friend class FVulkanWrappedComputePipelineState;
};


class FVulkanComputePipelineState : public FVulkanCommonPipelineState<ShaderStage::NumComputeStages>
{
	static constexpr uint32 ComputeShaderIndex = (uint32)ShaderStage::Compute;

public:
	FVulkanComputePipelineState(FVulkanDevice& InDevice, const FComputePipelineStateInitializer& Initializer);
	virtual ~FVulkanComputePipelineState();

	void Bind(FVulkanCommandBuffer& CommandBuffer);

	FVulkanComputeShader* GetComputeShader() const
	{
		return static_cast<FVulkanComputeShader*>(VulkanShaders[ComputeShaderIndex].GetReference());
	}

	const FVulkanShaderHeader& GetShaderCodeHeader() const
	{
		return VulkanShaders[ComputeShaderIndex]->GetCodeHeader();
	}

	const FSpecializationContainerType& GetSpecializationConstants() const
	{
		return GetStageSpecializationConstants(ComputeShaderIndex);
	}

	uint32 GetSpecializationHash() const
	{
		return GetStageSpecializationHash(ComputeShaderIndex);
	}

	// False when the Vulkan pipeline could not be created, mirrored on the RHI wrapper
	bool IsValid() const
	{
		return bIsValid;
	}

private:
	bool bIsValid = true;

	friend class FVulkanPipelineStateCacheManager;
};



class FVulkanGraphicsPipelineState : public FVulkanCommonPipelineState<ShaderStage::NumGraphicsStages>
{
public:
	FVulkanGraphicsPipelineState(FVulkanDevice& InDevice, const FGraphicsPipelineStateInitializer& PSOInitializer, const FGfxPipelineDesc& Desc, FVulkanPSOKey* Key);
	virtual ~FVulkanGraphicsPipelineState();

	const FVulkanVertexInputStateInfo& GetVertexInputState() const
	{
		return VertexInputState;
	}

	void Bind(FVulkanCommandBuffer& CommandBuffer);

	// True when this PSO is bound as shader objects (all graphics state dynamic), false when it is a regular pipeline (dynamic state from FillDynamicStates).
	// Shader objects can't be used with multiview (VUID-vkCmdDraw*-None-10772), so multiview PSOs are regular pipelines even on shader object devices.
	bool UsesShaderObjects() const
	{
		return bUsesShaderObjects;
	}

	FRHIGraphicsShader* GetShader(EShaderFrequency Frequency) const
	{
		switch (Frequency)
		{
		case SF_Vertex: return static_cast<FVulkanVertexShader*>(VulkanShaders[ShaderStage::Vertex].GetReference());
		case SF_Pixel: return static_cast<FVulkanPixelShader*>(VulkanShaders[ShaderStage::Pixel].GetReference());
#if PLATFORM_SUPPORTS_MESH_SHADERS
		case SF_Mesh: return static_cast<FVulkanMeshShader*>(VulkanShaders[ShaderStage::Mesh].GetReference());
		case SF_Amplification: return static_cast<FVulkanTaskShader*>(VulkanShaders[ShaderStage::Task].GetReference());
#endif
#if VULKAN_SUPPORTS_GEOMETRY_SHADERS
		case SF_Geometry: return static_cast<FVulkanGeometryShader*>(VulkanShaders[ShaderStage::Geometry].GetReference());
#endif
		default: return nullptr;
		}
	}

	VkPipeline GetPipelineLibrary(ShaderStage::EStage Stage);
	void SetOptimizedPipeline(VkPipeline FastLinkedPipeline, VkPipeline OptimizedPipeline);
	void GetOrCreateShaderModules(TRefCountPtr<FVulkanShaderModule>(&ShaderModulesOUT)[ShaderStage::NumGraphicsStages], FVulkanShader* const* Shaders);
	FVulkanShader::FSpirvCode GetPatchedSpirvCode(FVulkanShader* Shader);
	void PurgeShaderModules(FVulkanShader*const* Shaders);


	bool								bHasInputAttachments = false;
	uint8								MultiViewCount = 0;
	TEnumAsByte<EPrimitiveType>			PrimitiveType;

	FVulkanVertexInputStateInfo VertexInputState;
	const FGfxPipelineDesc Desc;
	const FVulkanRenderPass* RenderPass;

	FGraphEventRef InitializingEvent;

	FVulkanGraphicsPipelineStateLRUNode* LRUNode = nullptr;
	uint32 LRUFrame = UINT32_MAX;
	uint32 PipelineCacheSize = UINT32_MAX;
	uint64	PrecacheKey;// hash of elements relevant to the PSO cache
	FVulkanPSOKey VulkanKey;

	// Handles to linked shader objects if they exist
	TArray<VkShaderStageFlagBits, TInlineAllocator<ShaderStage::MaxActiveGraphicStages>> ShaderObjectStages;
	TArray<VkShaderEXT, TInlineAllocator<ShaderStage::MaxActiveGraphicStages>> ShaderObjects;

	enum class ELinkedShaderObjectState
	{
		NotAvailable,
		Queued,
		Available
	};
	std::atomic<ELinkedShaderObjectState> LinkedShaderObjectState = ELinkedShaderObjectState::NotAvailable;

#if VULKAN_PSO_CACHE_DEBUG
	FVertexDeclarationRHIRef VertexDeclarationRHI;
	FGraphicsPipelineStateInitializer PSOInitializer;
#endif

private:
	// Set once at construction, see UsesShaderObjects()
	bool bUsesShaderObjects = false;
};

// Returns a structure with all input attachments pre-configured
inline VkRenderingInputAttachmentIndexInfo GetDefaultRenderingInputAttachmentIndexInfo(uint32 NumColorAttachments)
{
	static uint32 InputAttachmentIndices[] = {
		(uint32)FVulkanShaderHeader::EAttachmentType::Depth,
		(uint32)FVulkanShaderHeader::EAttachmentType::Color0,
		(uint32)FVulkanShaderHeader::EAttachmentType::Color1,
		(uint32)FVulkanShaderHeader::EAttachmentType::Color2,
		(uint32)FVulkanShaderHeader::EAttachmentType::Color3,
		(uint32)FVulkanShaderHeader::EAttachmentType::Color4,
		(uint32)FVulkanShaderHeader::EAttachmentType::Color5,
		(uint32)FVulkanShaderHeader::EAttachmentType::Color6,
		(uint32)FVulkanShaderHeader::EAttachmentType::Color7,
	};

	static_assert(UE_ARRAY_COUNT(InputAttachmentIndices) == (uint32)FVulkanShaderHeader::EAttachmentType::Count,
		"Missing input attachment indices in static array!");

	VkRenderingInputAttachmentIndexInfo RenderingInputAttachmentIndexInfo = {
			.sType = VK_STRUCTURE_TYPE_RENDERING_INPUT_ATTACHMENT_INDEX_INFO,
			.pNext = nullptr,
			.colorAttachmentCount = NumColorAttachments,
			.pColorAttachmentInputIndices = &InputAttachmentIndices[(uint32)FVulkanShaderHeader::EAttachmentType::Color0],
			.pDepthInputAttachmentIndex = &InputAttachmentIndices[(uint32)FVulkanShaderHeader::EAttachmentType::Depth],
			.pStencilInputAttachmentIndex = nullptr
	};
	return RenderingInputAttachmentIndexInfo;
}


/**
 * RHI facing pipeline state objects. Their lifetime is driven by the RHI deferred deletion queue,
 * so the cache never hands out the same wrapper twice: every request gets a new wrapper around the
 * shared, immediately ref-counted Vulkan state. Wrappers must be created while holding the lock of
 * the cache container the state lives in.
 */
class FVulkanWrappedComputePipelineState : public FRHIComputePipelineState
{
public:
	explicit FVulkanWrappedComputePipelineState(FVulkanComputePipelineState* InComputePipelineState);
	~FVulkanWrappedComputePipelineState();

	FVulkanComputePipelineState* GetPipelineState() const
	{
		return ComputePipelineState;
	}

private:
	TRefCountPtr<FVulkanComputePipelineState> ComputePipelineState;
};

class FVulkanWrappedGraphicsPipelineState : public FRHIGraphicsPipelineState
{
public:
	explicit FVulkanWrappedGraphicsPipelineState(FVulkanGraphicsPipelineState* InGraphicsPipelineState);
	~FVulkanWrappedGraphicsPipelineState();

	FVulkanGraphicsPipelineState* GetPipelineState() const
	{
		return GraphicsPipelineState;
	}

	FRHIGraphicsShader* GetShader(EShaderFrequency Frequency) const override
	{
		return GraphicsPipelineState->GetShader(Frequency);
	}

private:
	TRefCountPtr<FVulkanGraphicsPipelineState> GraphicsPipelineState;
};

template<>
struct TVulkanResourceTraits<class FRHIComputePipelineState>
{
	typedef class FVulkanWrappedComputePipelineState TConcreteType;
};

template<>
struct TVulkanResourceTraits<FRHIGraphicsPipelineState>
{
	typedef FVulkanWrappedGraphicsPipelineState TConcreteType;
};
