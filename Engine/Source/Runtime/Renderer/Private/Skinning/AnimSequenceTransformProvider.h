// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/AnimSequenceTransformProviderData.h"
#include "Animation/Skeleton.h"
#include "Delegates/Delegate.h"
#include "Delegates/DelegateCombinations.h"
#include "RendererPrivateUtils.h"
#include "SceneExtensions.h"
#include "SkinningTransformProvider.h"
#include "SkinningSceneExtensionProxy.h"
#include "UnifiedBuffer.h"
#include "SpanAllocator.h"

class FAnimSequenceTransformProvider
	: public ISceneExtension
	, public IAnimSequenceTransformProvider
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FAnimSequenceTransformProvider);

public:
	FAnimSequenceTransformProvider(FScene& InScene);

	static bool ShouldCreateExtension(FScene& InScene);

	virtual void InitExtension(FScene& InScene) override;

	void RegisterProxy(FAnimSequenceTransformProviderProxy* Proxy) override;
	void UnregisterProxy(FAnimSequenceTransformProviderProxy* Proxy) override;

private:
	void ProvideGPUTransforms(FSkinningTransformProvider::FProviderContext& Context);
	void ProvideCPUTransforms(FSkinningTransformProvider::FProviderContext& Context);

	static void ComputeSinglePassGroupParams(
		uint32 NumCompactBones,
		uint32& OutGroupSize,
		uint32& OutInstancesPerGroup,
		uint32& OutSlotsPerInstance)
	{
		if (NumCompactBones > 256)
		{
			OutGroupSize = 0;
			OutInstancesPerGroup = 1;
			OutSlotsPerInstance = 0;
			return;
		}

		OutSlotsPerInstance = FMath::RoundUpToPowerOfTwo(NumCompactBones);

		if (NumCompactBones <= 64)
		{
			OutGroupSize = 64;
		}
		else if (NumCompactBones <= 128)
		{
			OutGroupSize = 128;
		}
		else
		{
			OutGroupSize = 256;
		}

		OutInstancesPerGroup = OutGroupSize / OutSlotsPerInstance;
	}

	struct FBoneTables
	{
		TArray<uint16> MeshToCompact;
		TArray<uint16> CompactToMesh;
		TArray<uint16> CompactToParent;
		TArray<uint16> CompactToTargetSkeleton;
		uint32 NumMeshBones = 0;
		uint32 NumCompactBones = 0;
	};

	void BuildBoneTables(
		FBoneTables& BoneTables,
		const USkinnedAsset* SkinnedMesh,
		const FSkeletalMeshLODRenderData& LODRenderData,
		bool bHasSocketsInBoneMap);

	struct FRetargetingTables
	{
		TArray<EBoneTranslationRetargetingMode::Type> Mode;
		TArray<FTransform3f> Transform;
		TArray<TTuple<FQuat4f, FQuat4f>> RefPoseRetargetQuats;
		TArray<uint16> CompactToAnim;
		TArray<uint16> AnimToCompact;
		bool bRequiresRefPoseRetarget = false;
	};

	void BuildRetargetingTables(
		FRetargetingTables& RetargetingTables,
		USkeleton* AnimSkeleton,
		const USkinnedAsset* MeshAsset,
		const FBoneTables& BoneTables);

	struct FLeafBonePathData
	{
		TArray<uint32> Buffer;
		uint32 NumLeafBones;
	};

	void BuildLeafBonePathData(FLeafBonePathData& OutLeafBonePathData, const FBoneTables& RemappingTables);

	struct FBufferAllocation
	{
		bool IsValid() const
		{
			return Count != 0;
		}

		uint32 Offset = 0;
		uint32 Count  = 0;
	};

	struct FBoneTransformWithScale
	{
		void SetTransform(const FTransform3f& Xfm)
		{
			SetRotation(Xfm.GetRotation());
			SetTranslation(Xfm.GetTranslation());
			SetScale(Xfm.GetScale3D().X);
		}

		void SetRotation(FQuat4f Q)
		{
			Rotation[0] = Q.X;
			Rotation[1] = Q.Y;
			Rotation[2] = Q.Z;
			Rotation[3] = Q.W;
		}

		void SetTranslation(FVector3f P)
		{
			Translation[0] = P.X;
			Translation[1] = P.Y;
			Translation[2] = P.Z;
		}

		void SetScale(float S)
		{
			Scale = S;
		}

		float Rotation[4];
		float Translation[3];
		float Scale;
	};

	using FSequenceRegistryKey = const UAnimSequence*;

	struct FMappingRegistryKey
	{
		FMappingRegistryKey() = default;

		FMappingRegistryKey(const USkeleton* InSourceSkeleton, const USkinnedAsset* InSkinnedAsset, uint32 InLODIndex, bool bInHasSocketsInBoneMap = false)
			: SourceSkeleton(InSourceSkeleton)
			, SkinnedAsset(InSkinnedAsset)
			, LODIndex(InLODIndex)
			, bHasSocketsInBoneMap(bInHasSocketsInBoneMap)
		{}

		const USkeleton* SourceSkeleton = nullptr;
		const USkinnedAsset* SkinnedAsset = nullptr;
		uint32 LODIndex = 0;
		bool bHasSocketsInBoneMap = false;

		bool operator==(const FMappingRegistryKey& Other) const
		{
			return SourceSkeleton == Other.SourceSkeleton && SkinnedAsset == Other.SkinnedAsset && LODIndex == Other.LODIndex && bHasSocketsInBoneMap == Other.bHasSocketsInBoneMap;
		}

		friend uint32 GetTypeHash(const FMappingRegistryKey& Key)
		{
			return PointerHash(Key.SourceSkeleton, PointerHash(Key.SkinnedAsset, HashCombine(Key.LODIndex, uint32(Key.bHasSocketsInBoneMap))));
		}
	};

	struct FSequence
	{
		FSequenceRegistryKey RegistryKey;
		FBufferAllocation BufferAllocation;
		const UAnimSequence* Sequence = nullptr;
		FFrameRate SampleRate;
		TBitArray<> FramesRequested;
		TBitArray<> FramesUploaded;
		uint32 NumFramesRequested = 0;
		uint32 NumFramesUploaded = 0;
		float PlayLength = 0.0f;
		uint32 RefCount = 0;
		uint32 NumFrames = 0;
		uint32 NumAnimBones = 0;
		uint32 NumSampleRateLevels = 0;
		uint32 CurrentSampleRateLevel = 0;
		uint32 TargetSampleRateLevel = 0;
		uint32 NextFrameToUpload = 0;

		int32 RequestFrame(int32 Index)
		{
			// Only request if at the lowest sample rate level (i.e. ignore the budget) and we haven't uploaded it already.
			if (!FramesUploaded[Index] && CurrentSampleRateLevel == NumSampleRateLevels)
			{
				auto Bit = FramesRequested[Index];
				if (!Bit)
				{
					Bit = true;
					NumFramesRequested++;
					return 1;
				}
			}
			return 0;
		}

		uint32 GetSampleStep() const;

		void GetKeyIndicesFromTime(int32& OutKey0, int32& OutKey1, float& OutAlpha, float Time) const;
	};

	struct FMapping
	{
		FBufferAllocation MappingTransformBufferAllocation;
		FBufferAllocation RetargetingDataBufferAllocation;
		TArray<FTransform3f> InvGlobalRefPoseTransforms;
		uint32 RetargetingTransformBufferOffset = 0;
		uint32 InvGlobalRefPoseTransformBufferOffset = 0;
		FRetargetingTables RetargetingTables;
		const USkeleton* SourceSkeleton = nullptr;
		const USkinnedAsset* SkinnedAsset = nullptr;
		uint32 LODIndex = 0;
		uint32 NumMeshBones = 0;
		uint32 NumCompactBones = 0;
		uint32 RefCount = 0;
		bool bHasSocketsInBoneMap = false;
	};

	struct FTrackData
	{
		const FMapping& Mapping;
		FSequence& Sequence;
		int32 SequenceIndex;
		float Position;
		float PreviousPosition;
		bool bHasPreviousPosition;
		bool bAutoPlay;
	};

	class FTrackHistory
	{
	public:
		static constexpr float Invalid = UE_MAX_FLT;

		struct FUpdateResult
		{
			uint8 bNeedsCurrent  : 1 = 0;
			uint8 bNeedsPrevious : 1 = 0;
		};

		FUpdateResult Update(const FTrackData& Track, int32 SlotIndex, bool bForceUpdate)
		{
			check(SlotIndex == 0 || SlotIndex == 1);

			FUpdateResult Result;
			Result.bNeedsCurrent  = bForceUpdate || Track.bAutoPlay;
			Result.bNeedsPrevious = bForceUpdate;

			// Auto-play always rebuilds current transforms. Caching is disabled because blending
			// between sequences with independent play rates makes reliable change detection impractical.
			if (!Track.bAutoPlay)
			{
				if (SequenceIndex != Track.SequenceIndex)
				{
					SequenceIndex = Track.SequenceIndex;
					Slots = FVector2f{ Invalid, Invalid };
				}

				Result.bNeedsCurrent  |= Slots[ SlotIndex] != Track.Position;
				Result.bNeedsPrevious |= Slots[!SlotIndex] != Track.PreviousPosition && Track.bHasPreviousPosition;
				Slots[SlotIndex] = Track.Position;

				if (Track.bHasPreviousPosition)
				{
					Slots[!SlotIndex] = Track.PreviousPosition;
				}
			}
			return Result;
		}

	private:
		int32 SequenceIndex = INDEX_NONE;
		FVector2f Slots{ Invalid, Invalid };
	};

	class FProxyUserData : public FInstancedSkinningSceneExtensionProxyUserData
	{
	public:
		FProxyUserData(FAnimSequenceTransformProviderProxy* Proxy);

		FSequence& GetSequence(const FAnimSequenceTrackPackedData& Data) const
		{
			return *Sequences[Sequences.IsValidIndex(Data.GetSequenceIndex()) ? Data.GetSequenceIndex() : 0];
		}

		const FMapping& GetMapping(const FAnimSequenceTrackPackedData& Data, uint32 LODIndex) const
		{
			check(LODIndex >= MinLODLevel && LODIndex < (uint32)LODs.Num());
			const int32 SequenceIndex = Sequences.IsValidIndex(Data.GetSequenceIndex()) ? Data.GetSequenceIndex() : 0;
			return *SequenceToMappingTable[SequenceIndex * LODs.Num() + LODIndex];
		}

		FTrackData GetTrackData(const FAnimSequenceTrackPackedData& Data, double WorldTime, uint32 LODIndex) const
		{
			FSequence& Sequence = GetSequence(Data);
			const float Position = Data.GetPosition(WorldTime, Sequence.PlayLength);
			const float PreviousPosition = Data.HasPreviousPosition() ? Data.GetPreviousPosition() : Position;

			return FTrackData
			{
				  .Mapping  = GetMapping(Data, LODIndex)
				, .Sequence = Sequence
				, .SequenceIndex = Data.GetSequenceIndex()
				, .Position = Position
				, .PreviousPosition = PreviousPosition
				, .bHasPreviousPosition = Data.HasPreviousPosition()
				, .bAutoPlay = Data.IsAutoPlay()
			};
		}

		struct FLOD
		{
			FBoneTables BoneTables;
			FLeafBonePathData LeafBonePathData;
			FBufferAllocation LeafBonePathBufferAllocation;
			int32 BoneMapBufferOffset = 0;
			bool bSinglePass = false;
			bool bUploaded = false;

			// Dispatch grouping params (computed at registration)
			uint32 GroupSize         = 0; // 64, 128, 256 for single-pass; 0 for 3-pass
			uint32 InstancesPerGroup = 1; // Wave-packing factor (single-pass only)
			uint32 SlotsPerInstance  = 0; // Power-of-two >= NumCompactBones (single-pass only)
			void*  DispatchGroup     = nullptr; // Points to per-frame FSinglePassDispatchGroup or FMultiPassDispatchGroup

			bool IsValid() const
			{
				return BoneTables.NumCompactBones != 0;
			}
		};

		FAnimSequenceTrackRenderPool& Tracks;
		TArray<FTrackHistory> TrackHistories;
		const FInstancedSkinningSceneExtensionProxy& SceneExtensionProxy;
		TArray<FSequence*> Sequences;
		TArray<FMapping*> Mappings;
		TArray<FMapping*> SequenceToMappingTable;
		TArray<FLOD> LODs;
		uint32 MinLODLevel = 0;
		uint32 NumMeshBones = 0;
		const EBoneTransformStorageMode TransformStorageMode;
	};

	TMap<FMappingRegistryKey, TUniquePtr<FMapping>> MappingRegistry;
	TMap<FSequenceRegistryKey, TUniquePtr<FSequence>> SequenceRegistry;

	TArray<FSequence*> SequencesToUpload;
	TArray<FMapping*> MappingsToUpload;
	TArray<FProxyUserData*> ProxyUserDatasToUpload;

	FSpanAllocator SequenceTransformAllocator;
	FRDGAsyncScatterUploadBuffer SequenceTransformUploadBuffer;
	TPersistentByteAddressBuffer<FBoneTransformWithScale> SequenceTransformPersistentBuffer;

	FSpanAllocator RetargetingDataAllocator;
	FRDGAsyncScatterUploadBuffer RetargetingDataUploadBuffer;
	TPersistentByteAddressBuffer<UE::HLSL::FBoneRetargetingData> RetargetingDataPersistentBuffer;

	FSpanAllocator LeafBonePathAllocator;
	FRDGAsyncScatterUploadBuffer LeafBonePathUploadBuffer;
	TPersistentByteAddressBuffer<uint32> LeafBonePathPersistentBuffer;

	FRDGAsyncScatterUploadBuffer SkinningTransformUploadBuffer;
};