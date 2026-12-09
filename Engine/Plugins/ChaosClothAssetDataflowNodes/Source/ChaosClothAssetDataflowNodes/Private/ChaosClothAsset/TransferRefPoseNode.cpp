// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosClothAsset/TransferRefPoseNode.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "Engine/SkeletalMesh.h"
#include "ReferenceSkeleton.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TransferRefPoseNode)

#define LOCTEXT_NAMESPACE "ChaosClothAssetTransferRefPoseNode"

namespace UE::Chaos::ClothAsset::Private
{
	/** Position moves with the bone delta. Direction only rotates. */
	enum class ESkinVectorType : uint8
	{
		Position,
		Direction
	};

	/** Composes a skeleton's local reference pose into component space. One pass, parents before children. */
	static TArray<FMatrix> BuildComposedRefPoseMatrices(const FReferenceSkeleton& InRefSkeleton)
	{
		const TArray<FTransform>& RawBonePose = InRefSkeleton.GetRawRefBonePose();
		const int32 NumBones = InRefSkeleton.GetRawBoneNum();

		TArray<FMatrix> ComposedMatrices;
		ComposedMatrices.SetNumUninitialized(NumBones);

		for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
		{
			ComposedMatrices[BoneIndex] = RawBonePose[BoneIndex].ToMatrixWithScale();

			const int32 ParentIndex = InRefSkeleton.GetRawParentIndex(BoneIndex);
			if (ParentIndex != INDEX_NONE)
			{
				ComposedMatrices[BoneIndex] *= ComposedMatrices[ParentIndex];
			}
		}

		return ComposedMatrices;
	}

	/**
	 * Builds the per-bone delta and new bone index, indexed by the current skeleton.
	 *
	 * A bone missing from the new skeleton gets an identity delta and an INDEX_NONE remap: its vertices stay put
	 * and that influence gets dropped.
	 */
	static void BuildBoneDeltasAndRemap(
		const FReferenceSkeleton& InCurrentRefSkeleton,
		const FReferenceSkeleton& InNewRefSkeleton,
		TArray<FMatrix44f>& OutBoneDeltas,
		TArray<int32>& OutBoneRemap)
	{
		const TArray<FMatrix> CurrentComposedRefPose = BuildComposedRefPoseMatrices(InCurrentRefSkeleton);
		const TArray<FMatrix> NewComposedRefPose = BuildComposedRefPoseMatrices(InNewRefSkeleton);

		const int32 NumCurrentBones = CurrentComposedRefPose.Num();

		OutBoneDeltas.Init(FMatrix44f::Identity, NumCurrentBones);
		OutBoneRemap.Init(INDEX_NONE, NumCurrentBones);

		for (int32 BoneIndex = 0; BoneIndex < NumCurrentBones; ++BoneIndex)
		{
			const FName BoneName = InCurrentRefSkeleton.GetBoneName(BoneIndex);
			const int32 NewBoneIndex = InNewRefSkeleton.FindBoneIndex(BoneName);

			if (NewComposedRefPose.IsValidIndex(NewBoneIndex))
			{
				// Narrow once per bone, not per vertex, to skin in float below.
				OutBoneDeltas[BoneIndex] = FMatrix44f(CurrentComposedRefPose[BoneIndex].Inverse() * NewComposedRefPose[NewBoneIndex]);
				OutBoneRemap[BoneIndex] = NewBoneIndex;
			}
		}
	}

	/** Skins one attribute array through the bone deltas. Arrays whose influences don't line up are left alone. */
	static void SkinVectorsToRefPose(
		TArrayView<FVector3f> InOutVectors,
		TConstArrayView<TArray<int32>> InBoneIndices,
		TConstArrayView<TArray<float>> InBoneWeights,
		TConstArrayView<FMatrix44f> InBoneDeltas,
		ESkinVectorType InVectorType)
	{
		const int32 NumVectors = InOutVectors.Num();
		if (InBoneIndices.Num() != NumVectors || InBoneWeights.Num() != NumVectors)
		{
			return;
		}

		for (int32 VertexIndex = 0; VertexIndex < NumVectors; ++VertexIndex)
		{
			TConstArrayView<int32> VertexBoneIndices = InBoneIndices[VertexIndex];
			TConstArrayView<float> VertexBoneWeights = InBoneWeights[VertexIndex];

			const FVector3f& SourceVector = InOutVectors[VertexIndex];
			FVector3f SkinnedVector = SourceVector;

			const int32 NumInfluences = FMath::Min(VertexBoneIndices.Num(), VertexBoneWeights.Num());
			for (int32 InfluenceIndex = 0; InfluenceIndex < NumInfluences; ++InfluenceIndex)
			{
				const float Weight = VertexBoneWeights[InfluenceIndex];
				if (Weight == 0.0f)
				{
					continue;
				}

				const int32 BoneIndex = VertexBoneIndices[InfluenceIndex];
				if (!InBoneDeltas.IsValidIndex(BoneIndex))
				{
					continue;
				}

				const FMatrix44f& BoneDelta = InBoneDeltas[BoneIndex];

				// Both return a TVector4. Narrow explicitly instead of relying on an implicit conversion.
				const FVector3f TransformedVector = (InVectorType == ESkinVectorType::Position) ?
					FVector3f(BoneDelta.TransformPosition(SourceVector)) :
					FVector3f(BoneDelta.TransformVector(SourceVector));

				// Accumulate the weighted difference, not the result, so an unmatched influence adds nothing.
				SkinnedVector += (TransformedVector - SourceVector) * Weight;
			}

			InOutVectors[VertexIndex] = (InVectorType == ESkinVectorType::Position) ? SkinnedVector : SkinnedVector.GetSafeNormal();
		}
	}

	/** Remaps influences to the new skeleton, dropping any bone it lacks. Returns true if it dropped one. */
	static bool RemapBoneIndices(
		TArrayView<TArray<int32>> InOutBoneIndices,
		TArrayView<TArray<float>> InOutBoneWeights,
		TConstArrayView<int32> InBoneRemap)
	{
		bool bDroppedAnyInfluence = false;

		const int32 NumVertices = FMath::Min(InOutBoneIndices.Num(), InOutBoneWeights.Num());
		for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
		{
			TArray<int32>& VertexBoneIndices = InOutBoneIndices[VertexIndex];
			TArray<float>& VertexBoneWeights = InOutBoneWeights[VertexIndex];

			const int32 NumInfluences = FMath::Min(VertexBoneIndices.Num(), VertexBoneWeights.Num());
			for (int32 InfluenceIndex = NumInfluences - 1; InfluenceIndex >= 0; --InfluenceIndex)
			{
				const int32 BoneIndex = VertexBoneIndices[InfluenceIndex];
				const int32 NewBoneIndex = InBoneRemap.IsValidIndex(BoneIndex) ? InBoneRemap[BoneIndex] : INDEX_NONE;

				if (NewBoneIndex == INDEX_NONE)
				{
					// Iterating backwards so these removals don't disturb the influences still to be visited.
					VertexBoneIndices.RemoveAt(InfluenceIndex);
					VertexBoneWeights.RemoveAt(InfluenceIndex);
					bDroppedAnyInfluence = true;
					continue;
				}

				VertexBoneIndices[InfluenceIndex] = NewBoneIndex;
			}
		}

		return bDroppedAnyInfluence;
	}
}

FChaosClothAssetTransferRefPoseNode::FChaosClothAssetTransferRefPoseNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&SkeletalMesh);
	RegisterOutputConnection(&Collection, &Collection);
}

void FChaosClothAssetTransferRefPoseNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	using namespace UE::Chaos::ClothAsset;
	using namespace UE::Chaos::ClothAsset::Private;

	if (Out->IsA(&Collection))
	{
		// Checked before the collection is gathered, so a pass-through copies nothing.
		const TObjectPtr<const USkeletalMesh>& NewSkeletalMesh = GetValue(Context, &SkeletalMesh);
		if (!NewSkeletalMesh)
		{
			Context.Warning(
				LOCTEXT("NoSkeletalMesh", "No Skeletal Mesh was specified, the collection is passed through unchanged."),
				this, Out);

			SafeForwardInput(Context, &Collection, &Collection);
			return;
		}

		FManagedArrayCollection InCollection = GetValue(Context, &Collection);
		const TSharedRef<FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InCollection));

		FCollectionClothFacade ClothFacade(ClothCollection);
		if (!ClothFacade.IsValid())
		{
			SafeForwardInput(Context, &Collection, &Collection);
			return;
		}

		// Read the current pose from the collection, not a second pin that could disagree with it.
		const FSoftObjectPath& CurrentSkeletalMeshPath = ClothFacade.GetSkeletalMeshSoftObjectPathName();
		const USkeletalMesh* CurrentSkeletalMesh = Cast<USkeletalMesh>(CurrentSkeletalMeshPath.TryLoad());
		if (!CurrentSkeletalMesh)
		{
			Context.Warning(
				FText::Format(
					LOCTEXT("NoCurrentSkeletalMesh", "The collection's Skeletal Mesh '{0}' could not be loaded, so its current pose is unknown. The collection is passed through unchanged."),
					FText::FromString(CurrentSkeletalMeshPath.ToString())),
				this, Out);

			SafeForwardInput(Context, &Collection, &Collection);
			return;
		}

		TArray<FMatrix44f> BoneDeltas;
		TArray<int32> BoneRemap;
		BuildBoneDeltasAndRemap(CurrentSkeletalMesh->GetRefSkeleton(), NewSkeletalMesh->GetRefSkeleton(), BoneDeltas, BoneRemap);

		bool bDroppedAnyInfluence = false;

		// Render mesh. Move the normal and tangents too, or lighting looks wrong.
		{
			const TConstArrayView<TArray<int32>> RenderBoneIndices = ClothFacade.GetRenderBoneIndices();
			const TConstArrayView<TArray<float>> RenderBoneWeights = ClothFacade.GetRenderBoneWeights();

			SkinVectorsToRefPose(ClothFacade.GetRenderPosition(), RenderBoneIndices, RenderBoneWeights, BoneDeltas, ESkinVectorType::Position);
			SkinVectorsToRefPose(ClothFacade.GetRenderNormal(), RenderBoneIndices, RenderBoneWeights, BoneDeltas, ESkinVectorType::Direction);
			SkinVectorsToRefPose(ClothFacade.GetRenderTangentU(), RenderBoneIndices, RenderBoneWeights, BoneDeltas, ESkinVectorType::Direction);
			SkinVectorsToRefPose(ClothFacade.GetRenderTangentV(), RenderBoneIndices, RenderBoneWeights, BoneDeltas, ESkinVectorType::Direction);

			bDroppedAnyInfluence |= RemapBoneIndices(ClothFacade.GetRenderBoneIndices(), ClothFacade.GetRenderBoneWeights(), BoneRemap);
		}

		// Sim mesh. Leave PreResizedSimPosition3D alone: it is the pre-resize reference shape.
		{
			const TConstArrayView<TArray<int32>> SimBoneIndices = ClothFacade.GetSimBoneIndices();
			const TConstArrayView<TArray<float>> SimBoneWeights = ClothFacade.GetSimBoneWeights();

			SkinVectorsToRefPose(ClothFacade.GetSimPosition3D(), SimBoneIndices, SimBoneWeights, BoneDeltas, ESkinVectorType::Position);
			SkinVectorsToRefPose(ClothFacade.GetSimNormal(), SimBoneIndices, SimBoneWeights, BoneDeltas, ESkinVectorType::Direction);

			bDroppedAnyInfluence |= RemapBoneIndices(ClothFacade.GetSimBoneIndices(), ClothFacade.GetSimBoneWeights(), BoneRemap);
		}

		if (bDroppedAnyInfluence)
		{
			Context.Warning(
				FText::Format(
					LOCTEXT("DroppedInfluences", "Some influences were weighted to bones that '{0}' does not contain and have been dropped. Those vertices keep their authored positions."),
					FText::FromString(NewSkeletalMesh->GetName())),
				this, Out);
		}

		// Adopt the new mesh last, after the deltas were measured against the old pose.
		ClothFacade.SetSkeletalMeshSoftObjectPathName(FSoftObjectPath(NewSkeletalMesh));

		SetValue(Context, MoveTemp(*ClothCollection), &Collection);
	}
}

#undef LOCTEXT_NAMESPACE
