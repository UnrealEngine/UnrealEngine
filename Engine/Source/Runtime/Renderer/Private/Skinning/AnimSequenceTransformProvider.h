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

	struct FBoneRetargetingTables
	{
		TArray<EBoneTranslationRetargetingMode::Type> Mode;
		TArray<FTransform3f> Transform;
		TArray<int32> AnimBoneIndex;
		TArray<TTuple<FQuat4f, FQuat4f>> RefPoseRetargetQuats;
		bool bRequiresRefPoseRetarget = false;
	};

	void BuildBoneRetargetingTables(FBoneRetargetingTables& BoneRetargetingTables, USkeleton* AnimSkeleton, const USkinnedAsset* MeshAsset);

	struct FLeafBonePathData
	{
		TArray<uint32> Buffer;
		uint32 NumLeafBones;
	};

	void BuildLeafBonePathData(FLeafBonePathData& OutLeafBonePathData, const FReferenceSkeleton& RefSkeleton);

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
			SetScale(Xfm.GetScale3D());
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

		void SetScale(FVector3f S)
		{
			Scale[0] = S.X;
			Scale[1] = S.Y;
			Scale[2] = S.Z;
		}

		float Rotation[4];
		float Translation[3];
		float Scale[3];
	};

	using FSequenceRegistryKey = const UAnimSequence*;

	struct FMappingRegistryKey
	{
		FMappingRegistryKey() = default;

		FMappingRegistryKey(const USkeleton* InSourceSkeleton, const USkinnedAsset* InSkinnedAsset)
			: SourceSkeleton(InSourceSkeleton)
			, SkinnedAsset(InSkinnedAsset)
		{}

		const USkeleton* SourceSkeleton = nullptr;
		const USkinnedAsset* SkinnedAsset = nullptr;

		bool operator==(const FMappingRegistryKey& Other) const
		{
			return SourceSkeleton == Other.SourceSkeleton && SkinnedAsset == Other.SkinnedAsset;
		}

		friend uint32 GetTypeHash(const FMappingRegistryKey& Key)
		{
			return PointerHash(Key.SourceSkeleton, PointerHash(Key.SkinnedAsset));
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
		FMappingRegistryKey RegistryKey;
		FBufferAllocation MappingTransformBufferAllocation;
		FBufferAllocation RetargetingDataBufferAllocation;
		TArray<FTransform3f> InvGlobalRefPoseTransforms;
		uint32 RetargetingTransformBufferOffset = 0;
		uint32 InvGlobalRefPoseTransformBufferOffset = 0;
		FBoneRetargetingTables BoneRetargetingTables;
		const USkeleton* SourceSkeleton = nullptr;
		const USkinnedAsset* SkinnedAsset = nullptr;
		uint32 RefCount = 0;
		uint32 NumMeshBones = 0;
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

		FUpdateResult Update(const FAnimSequenceTrackRenderData& RenderData, int32 SlotIndex, bool bForceUpdate)
		{
			FUpdateResult Result;
			Result.bNeedsCurrent  = bForceUpdate;
			Result.bNeedsPrevious = bForceUpdate;
			UpdateSlot(SourceSequenceIndex, SourceSlots, RenderData.GetSource(), SlotIndex, Result);
			UpdateSlot(TargetSequenceIndex, TargetSlots, RenderData.GetTarget(), SlotIndex, Result);
			return Result;
		}

	private:
		void UpdateSlot(int32& SequenceIndex, FVector2f& Slots, const FAnimSequenceTrackPackedData& Data, int32 InCurrentSlot, FUpdateResult& Result)
		{
			if (SequenceIndex != Data.GetSequenceIndex())
			{
				SequenceIndex = Data.GetSequenceIndex();
				Slots = FVector2f{ Invalid, Invalid };
			}

			Result.bNeedsCurrent  |= Slots[ InCurrentSlot] != Data.GetPosition();
			Result.bNeedsPrevious |= Slots[!InCurrentSlot] != Data.GetPreviousPosition() && Data.HasPreviousPosition();
			Slots[InCurrentSlot] = Data.GetPosition();

			if (Data.HasPreviousPosition())
			{
				Slots[!InCurrentSlot] = Data.GetPreviousPosition();
			}
		}

		int32 SourceSequenceIndex = INDEX_NONE;
		int32 TargetSequenceIndex = INDEX_NONE;
		FVector2f SourceSlots{ Invalid, Invalid };
		FVector2f TargetSlots{ Invalid, Invalid };
	};

	class FProxyUserData : public FInstancedSkinningSceneExtensionProxyUserData
	{
	public:
		FProxyUserData(FAnimSequenceTransformProviderProxy* Proxy);

		const FMapping& GetMapping(const FAnimSequenceTrackPackedData& Data) const
		{
			const int32 SequenceIndex = SequenceToMappingTable.IsValidIndex(Data.GetSequenceIndex()) ? Data.GetSequenceIndex() : 0;
			return *SequenceToMappingTable[SequenceIndex];
		}

		FSequence& GetSequence(const FAnimSequenceTrackPackedData& Data) const
		{
			return *Sequences[Sequences.IsValidIndex(Data.GetSequenceIndex()) ? Data.GetSequenceIndex() : 0];
		}

		FAnimSequenceTrackRenderPool& Tracks;
		TArray<FTrackHistory> TrackHistories;
		const FInstancedSkinningSceneExtensionProxy& SceneExtensionProxy;
		TArray<FSequence*> Sequences;
		TArray<FMapping*> SequenceToMappingTable;
		TArray<FMapping*> Mappings;
		FLeafBonePathData LeafBonePathData;
		FBufferAllocation LeafBonePathBufferAllocation;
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