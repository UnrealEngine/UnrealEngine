// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Rendering/MultiSizeIndexContainer.h"
#include "Rendering/SkeletalMeshVertexBuffer.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "Rendering/ColorVertexBuffer.h"
#include "Rendering/SkeletalMeshDuplicatedVerticesBuffer.h"
#include "Rendering/SkeletalMeshVertexClothBuffer.h"
#include "Rendering/MorphTargetVertexInfoBuffers.h"
#include "Rendering/SkeletalMeshHalfEdgeBuffer.h"
#include "SkeletalMeshTypes.h"
#include "BoneIndices.h"
#include "StaticMeshResources.h"
#include "GPUSkinVertexFactory.h"
#include "Animation/SkeletalMeshVertexAttribute.h"
#include "Rendering/SkinWeightProfile.h"
#include "Templates/RefCounting.h"

#define UE_API ENGINE_API

class FStripDataFlags;
class USkinnedAsset;
class FMorphTargetDeltaIterator;
#if WITH_EDITOR
class FSkeletalMeshLODModel;
struct FSkeletalMeshVertexAttributeInfo;
#endif // WITH_EDITOR

/** Flags used when building vertex buffers. */
enum class ESkeletalMeshVertexFlags : uint8
{
	None								= 0x0,
	UseFullPrecisionUVs					= 0x1,
	HasVertexColors						= 0x2,
	UseHighPrecisionTangentBasis		= 0x4,
	UseBackwardsCompatibleF16TruncUVs	= 0x8,
	UseHighPrecisionWeights				= 0x10,
};
ENUM_CLASS_FLAGS(ESkeletalMeshVertexFlags);

/** Immutable ref-counted bone index map shared across sections and LODs. */
class FSkelMeshBoneMap
{
	struct FStorage : public TRefCountingMixin<FStorage>
	{
		TArray<FBoneIndexType> Bones;
	};

	TRefCountPtr<FStorage> Storage;

	static TRefCountPtr<FStorage> CreateStorage(TConstArrayView<FBoneIndexType> InBones)
	{
		if (InBones.IsEmpty())
		{
			return {};
		}

		TRefCountPtr<FStorage> Result(new FStorage());
		Result->Bones.Append(InBones.GetData(), InBones.Num());
		return Result;
	}

	static TRefCountPtr<FStorage> CreateStorage(TArray<FBoneIndexType>&& InBones)
	{
		if (InBones.IsEmpty())
		{
			return {};
		}

		TRefCountPtr<FStorage> Result(new FStorage());
		Result->Bones = MoveTemp(InBones);
		return Result;
	}

public:
	using ElementType = FBoneIndexType;
	using SizeType = int32;

	FSkelMeshBoneMap() = default;
	FSkelMeshBoneMap(const FSkelMeshBoneMap&) = default;
	FSkelMeshBoneMap(FSkelMeshBoneMap&&) = default;
	~FSkelMeshBoneMap() = default;

	explicit FSkelMeshBoneMap(TConstArrayView<FBoneIndexType> InBones)
		: Storage(CreateStorage(InBones))
	{
	}

	explicit FSkelMeshBoneMap(TArray<FBoneIndexType>&& InBones)
		: Storage(CreateStorage(MoveTemp(InBones)))
	{
	}

	FSkelMeshBoneMap& operator=(const FSkelMeshBoneMap&) = default;
	FSkelMeshBoneMap& operator=(FSkelMeshBoneMap&&) = default;

	const FBoneIndexType* GetData() const
	{
		return Storage.IsValid() ? Storage->Bones.GetData() : nullptr;
	}

	int32 Num() const
	{
		return Storage.IsValid() ? Storage->Bones.Num() : 0;
	}

	bool IsEmpty() const
	{
		return Num() == 0;
	}

	bool IsValidIndex(int32 Index) const
	{
		return Index >= 0 && Index < Num();
	}

	FBoneIndexType operator[](int32 Index) const
	{
		check(IsValidIndex(Index));
		return Storage->Bones[Index];
	}

	const FBoneIndexType* begin() const
	{
		return GetData();
	}

	const FBoneIndexType* end() const
	{
		return GetData() + Num();
	}

	bool Contains(FBoneIndexType BoneIndex) const
	{
		return Find(BoneIndex) != INDEX_NONE;
	}

	int32 Find(FBoneIndexType BoneIndex) const
	{
		return Storage.IsValid() ? Storage->Bones.Find(BoneIndex) : INDEX_NONE;
	}

	bool operator==(const FSkelMeshBoneMap& Other) const
	{
		if (Storage.GetReference() == Other.Storage.GetReference())
		{
			return true;
		}

		const int32 Count = Num();
		if (Count != Other.Num())
		{
			return false;
		}

		return Count == 0 || FMemory::Memcmp(GetData(), Other.GetData(), static_cast<SIZE_T>(Count) * sizeof(FBoneIndexType)) == 0;
	}

	bool IsSharedWith(const FSkelMeshBoneMap& Other) const
	{
		return Storage.IsValid() && Storage.GetReference() == Other.Storage.GetReference();
	}

	void Reset()
	{
		Storage.SafeRelease();
	}

	SIZE_T GetAllocatedSize() const
	{
		return Storage.IsValid() ? sizeof(FStorage) + Storage->Bones.GetAllocatedSize() : 0;
	}

	UE_API friend FArchive& operator<<(FArchive& Ar, FSkelMeshBoneMap& BoneMap);
};

template <>
struct TIsContiguousContainer<FSkelMeshBoneMap>
{
	static constexpr bool Value = true;
};

struct FMorphTargetLODRenderMetadata
{
	TArray<int32> SectionIndices;
	int32 NumDeltas = 0;

	friend FArchive& operator<<(FArchive& Ar, FMorphTargetLODRenderMetadata& Metadata)
	{
		Ar << Metadata.SectionIndices;
		Ar << Metadata.NumDeltas;
		return Ar;
	}
};

struct FSkelMeshRenderSection
{
	/** Material (texture) used for this section. */
	uint16 MaterialIndex;

	/** The offset of this section's indices in the LOD's index buffer. */
	uint32 BaseIndex;
	
	/** The number of triangles in this section. */
	uint32 NumTriangles;
	
#if WITH_EDITOR
	/** The offset of this section's indices in the LOD's wireframe index buffer, if defined. */
	uint32 WireframeBaseIndex;
	
	/** The number of wire line segments in this section, if wireframe is defined. */
	uint32 NumWireLines;
#endif	

	/** This section will recompute tangent in runtime */
	bool bRecomputeTangent;

	/** This section will cast shadow */
	bool bCastShadow;

	/** If true, this section will be visible in ray tracing effects. Turning this off will remove it from ray traced reflections, shadows, etc. */
	bool bVisibleInRayTracing;

	/** If true, this section contains a unified bone map, meaning all other sections contain the same map with the union of all bones. */
	bool bUnifiedBoneMap;

	/** Which channel for masking the recompute tangents */
	ESkinVertexColorChannel RecomputeTangentsVertexMaskChannel;

	/** The offset into the LOD's vertex buffer of this section's vertices. */
	uint32 BaseVertexIndex;

	UE_DEPRECATED(5.8, "Use ClothMappingDataLODs instead.")
	TArray<FMeshToMeshVertData> ClothMappingData_DEPRECATED;

	/**
	 * The cloth deformer mapping data to each of the required cloth LOD.
	 * Raytracing may require a different deformer LOD to the one being simulated/rendered.
	 * The outer array index represents the LOD bias. The inner array indexes the vertex data.
	 * If this LODModel is LOD3, ClothMappingDataLODs[1] will point to defomer data using LOD2,
	 * and ClothMappingDataLODs[2] will point to defomer data that are using cloth LOD1, ...etc.
	 * ClothMappingDataLODs[0] always point to defomer data of the same cloth LOD, this is
	 * convenient for cases where the cloth LOD bias is not known or required.
	 */
	TArray<TArray<FMeshToMeshVertData>> ClothMappingDataLODs;

	/** The bones which are used by the vertices of this section. Indices of bones in the USkeletalMesh::RefSkeleton array */
	FSkelMeshBoneMap BoneMap;

	/** The number of vertices in this section. */
	uint32 NumVertices;

	/** max # of bones used to skin the vertices in this section */
	int32 MaxBoneInfluences;

	// INDEX_NONE if not set
	int16 CorrespondClothAssetIndex;

	/** Clothing data for this section, clothing is only present if ClothingData.IsValid() returns true */
	FClothingSectionData ClothingData;

	/** Index Buffer containting all duplicated vertices in the section and a buffer containing which indices into the index buffer are relevant per vertex **/
	FDuplicatedVerticesBuffer DuplicatedVerticesBuffer;

	/** Disabled sections will not be collected when rendering, controlled from the source section in the skeletal mesh asset */
	bool bDisabled;

	FSkelMeshRenderSection()
		: MaterialIndex(0)
		, BaseIndex(0)
		, NumTriangles(0)
#if WITH_EDITOR
		, WireframeBaseIndex(0)
		, NumWireLines(0)
#endif
		, bRecomputeTangent(false)
		, bCastShadow(true)
		, bVisibleInRayTracing(true)
		, bUnifiedBoneMap(false)
		, RecomputeTangentsVertexMaskChannel(ESkinVertexColorChannel::None)
		, BaseVertexIndex(0)
		, NumVertices(0)
		, MaxBoneInfluences(4)
		, CorrespondClothAssetIndex(-1)
		, bDisabled(false)
	{}

	inline bool HasUnifiedBoneMap() const
	{
		return bUnifiedBoneMap;
	}

	inline bool HasClothingData() const
	{
		constexpr int32 ClothLODBias = 0;  // Must at least have the mapping for the matching cloth LOD
		return ClothMappingDataLODs.Num() && ClothMappingDataLODs[ClothLODBias].Num();
	}

	/** The cloth mapping holds the same number of influences for each of the section's vertices. */
	inline uint32 GetNumClothInfluencesPerVertex() const
	{
		constexpr int32 ClothLODBias = 0;
		const uint32 NumClothWeights = ClothMappingDataLODs.Num() ? uint32(ClothMappingDataLODs[ClothLODBias].Num()) : 0;
		check(NumClothWeights % NumVertices == 0);
		return NumClothWeights / NumVertices;
	}

	inline int32 GetVertexBufferIndex() const
	{
		return BaseVertexIndex;
	}

	inline int32 GetNumVertices() const
	{
		return NumVertices;
	}

	inline bool IsValid() const
	{
		return NumTriangles > 0 && !bDisabled;
	}

	UE_API friend FArchive& operator<<(FArchive& Ar, FSkelMeshRenderSection& S);
};

class FSkeletalMeshLODRenderData : public UE::Private::FQueryableRefCountedObject
{
public:
	UE_DEPRECATED(5.8, "Temporary fix. Do not use in production code")
	mutable FTransactionallySafeCriticalSection RenderDataMutex;

	/** Info about each section of this LOD for rendering */
	TArray<FSkelMeshRenderSection>	RenderSections;

	// Index Buffer (MultiSize: 16bit or 32bit)
	FMultiSizeIndexContainer	MultiSizeIndexContainer;

#if WITH_EDITOR
	// Index Buffer for wireframe display in the editor (MultiSize: 16bit or 32bit)
	// The indices come in pairs, each defining a line segment, drawn with PT_LineList
	// If this buffer is not defined, then MultiSizeIndexContainer is used instead and
	// the triangle wireframe is shown instead.
	FMultiSizeIndexContainer	MultiSizeWireframeIndexContainer;
#endif
	
	/** static vertices from chunks for skinning on GPU */
	FStaticMeshVertexBuffers	StaticVertexBuffers;

	/** Skin weights for skinning */
	FSkinWeightVertexBuffer		SkinWeightVertexBuffer;

	/** A buffer for cloth mesh-mesh mapping */
	FSkeletalMeshVertexClothBuffer	ClothVertexBuffer;

	/** GPU and CPU compressed delta access data for morph targets on this LOD */
	FMorphTargetVertexInfoBuffers	MorphTargetVertexInfoBuffers;

	/** Inline per-morph metadata indexed by USkinnedAsset::GetMorphTargetNames(), resident even when bulk data is streamed out */
	TArray<FMorphTargetLODRenderMetadata> MorphTargetMetadata;

	/** Skin weight profile data structures, can contain multiple profiles and their runtime FSkinWeightVertexBuffer */
	FSkinWeightProfilesData SkinWeightProfilesData;

	FSkeletalMeshVertexAttributeRenderData VertexAttributeBuffers;

	/** GPU buffer for half edge data of an LOD, useful for mesh deformers */
	FSkeletalMeshHalfEdgeBuffer HalfEdgeBuffer;

	TArray<FBoneIndexType> ActiveBoneIndices;

	TArray<FBoneIndexType> RequiredBones;

	uint32 BuffersSize;

	/** Precooked ray tracing geometry. Used as source data to build skeletal mesh instance ray tracing geometry. */
	FRayTracingGeometry SourceRayTracingGeometry;

	FByteBulkData StreamingBulkData;

	/** Whether buffers of this LOD is inlined (i.e. stored in .uexp instead of .ubulk) */
	uint32 bStreamedDataInlined : 1;
	/** Whether this LOD is below MinLod */
	uint32 bIsLODOptional : 1;

#if RHI_RAYTRACING
	/** The references whose init or release command has run, one per reference; owns StaticRayTracingGeometry's lifetime, and mesh streaming reads it on the render thread */
	int32 NumReferencingStaticSkeletalMeshObjects_RenderThread = 0;
	/** Static ray tracing geometry, only initialized when bRenderStatic = true on any skeletal mesh scene proxy*/
	FRayTracingGeometry StaticRayTracingGeometry;
#endif

	/**
	* Initialize the LOD's render resources.
	*
	* @param Parent Parent mesh
	*/
	void InitResources(bool bNeedsVertexColors, int32 LODIndex, USkinnedAsset* Owner);

	void InitMorphResources();

	/** Returns true if MorphIndex has morph deltas on this LOD. */
	UE_API bool HasMorphTargetData(int32 MorphIndex) const;

	/** Returns a CPU delta iterator over MorphTargetVertexInfoBuffers for MorphIndex when CPU morph data is resident. */
	UE_API FMorphTargetDeltaIterator GetMorphTargetDeltaIterator(int32 MorphIndex) const;

	/** Populates inline MorphTargetMetadata from the owning asset's morph data for LODIndex. */
	UE_API void SyncMorphTargetMetadataFromOwner(const USkinnedAsset* Owner, int32 LODIndex);

	/**
	* Releases the LOD's render resources.
	*/
	UE_API void ReleaseResources();

	/**
	* Releases the LOD's CPU render resources.
	*/
	void ReleaseCPUResources(bool bForStreaming = false);

	/** Constructor (default) */
	FSkeletalMeshLODRenderData(bool bAddRef = true)
		: BuffersSize(0)
		, bStreamedDataInlined(true)
		, bIsLODOptional(false)
		, bIsDataReady(false)
	{
		if (bAddRef)
		{
			AddRef();
		}
	}

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	inline ~FSkeletalMeshLODRenderData()
	{
		check(GetRefCount() == 0);
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS


	/**
	* Special serialize function passing the owning UObject along as required by FUnytpedBulkData
	* serialization.
	*
	* @param	Ar		Archive to serialize with
	* @param	Owner	UObject this structure is serialized within
	* @param	Idx		Index of current array entry being serialized
	*/
	void Serialize(FArchive& Ar, UObject* Owner, int32 Idx);

	/**
	* Serialize the portion of data that might be streamed
	* @param bNeedsCPUAcces - Whether something requires keeping CPU copy of resources (see ShouldKeepCPUResources)
	* @param bForceKeepCPUResources - Whether we want to force keeping CPU resources
	* @return Size of streamed LOD data in bytes
	*/
	UE_API void SerializeStreamedData(FArchive& Ar, USkinnedAsset* Owner, int32 LODIdx, uint8 ClassStripFlags, bool bNeedsCPUAccess, bool bForceKeepCPUResources);

	void SerializeAvailabilityInfo(FArchive& Ar, int32 LODIdx, const FStripDataFlags& StripFlags, bool bNeedsCPUAccess);

#if WITH_EDITOR

	struct FBuildSettings
	{
		FBuildSettings() {}

		FSkelMeshBoneMap UnifiedBoneMap;
		ESkeletalMeshVertexFlags BuildFlags = ESkeletalMeshVertexFlags::None;
		bool bBuildHalfEdgeBuffers = false;
		/**
		 * Sort and normalize skin weights when storing them as 8 bits (see ESkeletalMeshBuildVersion::NormalizedEightBitSkinWeights)
		 * Off by default to preserve the legacy behavior.
		 */
		bool bNormalizeEightBitSkinWeights = false;
		/**
		 * Target platform for per-platform vertex attribute filtering (only set on direct-conversion builds;
		 * when null, falls back to IsEnabledForRender() to preserve legacy behavior).
		 */
		const ITargetPlatform* TargetPlatform = nullptr;
	};
	
	/**
	 * Initialize render data (e.g. vertex buffers) from model info
	 * @param InLODModel The model to build the render data from.
	 * @param InVertexAttributeInfos The vertex attributes to possibly include and their stored data type.
	 * @param InBuildSettings Forwards relevant settings from LodInfo, See ESkeletalMeshVertexFlags.
	 */
	void UE_API BuildFromLODModel(
		const FSkeletalMeshLODModel* InLODModel,
		TConstArrayView<FSkeletalMeshVertexAttributeInfo> InVertexAttributeInfos = {},
		const FBuildSettings& InBuildSettings = FBuildSettings{}
		);

	/**
	 * Sort skin weights by descending weight and normalize them to 8 bits, distributing the rounding error so that they sum to exactly 255.
	 * The normalized weights are written back mapped to the 16-bit range. Used when bNormalizeEightBitSkinWeights is set.
	 * Both views must have the same size, no larger than MAX_TOTAL_INFLUENCES.
	 * Like FBoneWeights, only the InMaxInfluences strongest influences are kept, and the others are discarded before normalizing.
	 */
	static UE_API void NormalizeEightBitSkinWeights(TArrayView<FBoneIndexType> InOutInfluenceBones, TArrayView<uint16> InOutInfluenceWeights, int32 InMaxInfluences = MAX_TOTAL_INFLUENCES);
#endif // WITH_EDITOR

	inline bool HasUnifiedBoneMap() const
	{
		return !RenderSections.IsEmpty() && RenderSections[0].bUnifiedBoneMap && !RenderSections[0].BoneMap.IsEmpty();
	}

	inline TConstArrayView<FBoneIndexType> GetUnifiedBoneMap() const
	{
		return HasUnifiedBoneMap() ? TConstArrayView<FBoneIndexType>(RenderSections[0].BoneMap) : TConstArrayView<FBoneIndexType>{};
	}

	uint32 GetNumVertices() const
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		UE::TScopeLock Lock(RenderDataMutex);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		
		return StaticVertexBuffers.PositionVertexBuffer.GetNumVertices();
	}

	uint32 GetVertexBufferMaxBoneInfluences() const
	{
		return SkinWeightVertexBuffer.GetMaxBoneInfluences();
	}

	bool DoesVertexBufferUse16BitBoneIndex() const
	{
		return SkinWeightVertexBuffer.Use16BitBoneIndex();
	}

	uint32 GetNumTexCoords() const
	{
		return StaticVertexBuffers.StaticMeshVertexBuffer.GetNumTexCoords();
	}

	/** Checks whether or not the skin weight buffer has been overridden 'by default' and if not return the original Skin Weight buffer */
	FSkinWeightVertexBuffer* GetSkinWeightVertexBuffer() 
	{
		FSkinWeightVertexBuffer* OverrideBuffer = SkinWeightProfilesData.GetDefaultOverrideBuffer();
		return OverrideBuffer != nullptr ? OverrideBuffer : &SkinWeightVertexBuffer;
	}
	
	/** Checks whether or not the skin weight buffer has been overridden 'by default' and if not return the original Skin Weight buffer */
	const FSkinWeightVertexBuffer* GetSkinWeightVertexBuffer() const
	{
		FSkinWeightVertexBuffer* OverrideBuffer = SkinWeightProfilesData.GetDefaultOverrideBuffer();
		return OverrideBuffer != nullptr ? OverrideBuffer : &SkinWeightVertexBuffer;
	}
	
	FSkinWeightVertexBuffer* GetSkinWeightProfileVertexBuffer(const FSkinWeightProfileStack& InProfileStack);

	/** Utility function for returning total number of faces in this LOD. */
	UE_API int32 GetTotalFaces() const;

	/**
	* @return true if any chunks have cloth data.
	*/
	UE_API bool HasClothData() const;

	/** Utility for finding the section that a particular vertex is in. */
	UE_API void GetSectionFromVertexIndex(int32 InVertIndex, int32& OutSectionIndex, int32& OutVertIndex) const;

	/**
	* Get Resource Size
	*/
	UE_API void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) const;

	/** Get the estimated memory overhead of buffers marked as NeedsCPUAccess. */
	SIZE_T GetCPUAccessMemoryOverhead() const;

	// O(1)
	// @return -1 if not found
	uint32 FindSectionIndex(const FSkelMeshRenderSection& Section) const;

	UE_API int32 NumNonClothingSections() const;

	void IncrementMemoryStats(bool bNeedsVertexColors);
	void DecrementMemoryStats();

	static bool ShouldForceKeepCPUResources();
	static bool ShouldKeepCPUResources(const USkinnedAsset* SkinnedAsset, int32 LODIdx, bool bForceKeep);

	/** 
	* @return Returns true if data is not being streamed/serialized in and is ready for use. If data is being serialized i.e. in midst 
	* of Serialize(...) where data is being loaded in, especially from a different thread, this will return false. This is an atomic
	* load and may not be suitable for perf-critical paths. 
	*/
	bool IsDataReady() const { return bIsDataReady.Load(); }

private:
	enum EClassDataStripFlag : uint8
	{
		CDSF_AdjacencyData_DEPRECATED = 1,
		CDSF_MinLodData = 2
	};

	static uint8 GenerateClassStripFlags(FArchive& Ar, const USkinnedAsset* OwnerMesh, int32 LODIdx);

	static bool IsLODCookedOut(const ITargetPlatform* TargetPlatform, const USkinnedAsset* SkinnedAsset, int32 LODIdx, bool bIsBelowMinLOD);

	static bool IsLODInlined(const ITargetPlatform* TargetPlatform, const USkinnedAsset* SkinnedAsset, int32 LODIdx, bool bIsBelowMinLOD);

	static int32 GetNumOptionalLODsAllowed(const ITargetPlatform* TargetPlatform, const USkinnedAsset* SkinnedAsset);

	inline void SetIsDataReady(bool bReady) { bIsDataReady.Store(bReady); }

	/** Atomic bool to indicate if required data has been streamed/serialized in. */
	TAtomic<bool> bIsDataReady;

	friend class FSkeletalMeshRenderData;
};

#undef UE_API
