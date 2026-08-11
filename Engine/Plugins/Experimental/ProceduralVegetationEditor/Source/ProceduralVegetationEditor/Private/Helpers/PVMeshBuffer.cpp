// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVMeshBuffer.h"

#include "MeshDescriptionBuilder.h"
#include "ScopedTransaction.h"
#include "SkeletalMeshAttributes.h"

#include "Animation/Skeleton.h"

#include "Async/ParallelFor.h"

#include "DynamicMesh/DynamicMesh3.h"

#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"

#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/GeometryCollectionAlgo.h"

#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkinWeightProfile.h"

#define LOCTEXT_NAMESPACE "PVDynamicMesh"

namespace PV::Export
{
	namespace
	{
		// A valid binormal sign is always +/-1, but MeshDescription defaults the attribute to 0.0f and several
		// importers never author it. Leaking a 0 produces a zero bitangent at build time, which invalidates the
		// tangents of every other source merged into this buffer.
		float SanitizeBinormalSign(const double SourceSign)
		{
			return SourceSign < 0.0 ? -1.0f : 1.0f;
		}

		// Normals are covariant. FTransform cannot shear, so the inverse-transpose reduces to rotating the normal
		// pre-scaled by the reciprocal scale. This also flips the normal for mirroring transforms.
		FVector3d TransformNormal(const FQuat& Rotation, const FVector& InverseScale, const FVector3f& Normal)
		{
			return Rotation.RotateVector(InverseScale * FVector3d(Normal)).GetSafeNormal();
		}

		// Number of bones a source contributes, so serial layout and the parallel writer agree.
		int32 GetNumBonesToAdd(const bool bSourceHasBones, const int32 SourceBoneCount, const FAppendFromMeshOptions& Options)
		{
			if (Options.bCopyBones && bSourceHasBones)
			{
				return SourceBoneCount;
			}
			return Options.bCreateDefaultBoneHierarchy ? 1 : 0;
		}

		// Closest bone (by world-space location) among Bones[0, SearchLimit). INDEX_NONE if none.
		int32 FindClosestBoneIndex(const TArray<FPVMeshBone>& Bones, const int32 SearchLimit, const FVector& WorldLocation)
		{
			int32 ClosestIndex = INDEX_NONE;
			double MinDistanceSq = TNumericLimits<double>::Max();
			for (int32 BoneIndex = 0; BoneIndex < SearchLimit; ++BoneIndex)
			{
				const double DistanceSq = FVector::DistSquared(Bones[BoneIndex].BoneTransform.GetLocation(), WorldLocation);
				if (DistanceSq < MinDistanceSq)
				{
					MinDistanceSq = DistanceSq;
					ClosestIndex = BoneIndex;
				}
			}
			return ClosestIndex;
		}

		// Resolve the parent of a root bone. EffectiveRoot is the live target root (INDEX_NONE if none yet).
		int32 ResolveRootParent(
			const FAppendFromMeshOptions& Options,
			const int32 EffectiveRoot,
			const TArray<FPVMeshBone>& Bones,
			const int32 SearchLimit,
			const FVector& WorldLocation,
			const int32 BoneParentsEntry
		)
		{
			switch (Options.BoneParentCopyBehavior)
			{
			case EBoneParentCopyBehavior::CreateRootBones:
				return INDEX_NONE;
			case EBoneParentCopyBehavior::UseClosestBoneAsParent:
				return FindClosestBoneIndex(Bones, SearchLimit, WorldLocation);
			case EBoneParentCopyBehavior::UseBoneParents:
				return Options.GetParentBone(BoneParentsEntry);
			case EBoneParentCopyBehavior::UseRootBoneAsParent:
			default:
				return EffectiveRoot;
			}
		}
	}

	void FPVMeshBuffer::CopyToStaticMesh(const TObjectPtr<UStaticMesh> InStaticMesh, const int32 LODIndex)
	{
		FScopedTransaction Transaction(LOCTEXT("UpdateStaticMesh", "Update Static Mesh"));

		FlushRenderingCommands();

		InStaticMesh->SetFlags(RF_Transactional);
		InStaticMesh->Modify();

		if (InStaticMesh->GetNumSourceModels() == 0)
		{
			InStaticMesh->SetNumSourceModels(1);
		}

		FMeshDescription* MeshDescription = InStaticMesh->CreateMeshDescription(LODIndex);
		InStaticMesh->ModifyMeshDescription(LODIndex);

		FCopyToMeshOptions Options;
		Options.bCopyBones = false;
		CopyToMeshDescription(MeshDescription, Options);

		InStaticMesh->CommitMeshDescription(LODIndex);

		InStaticMesh->GetStaticMaterials().Empty();
		for (const FSoftObjectPath& Material : UniqueMaterials)
		{
			InStaticMesh->AddMaterial(Cast<UMaterialInterface>(Material.TryLoad()));
		}
	}

	void FPVMeshBuffer::CopyToSkeletalMesh(const TObjectPtr<USkeletalMesh> InSkeletalMesh, const int32 LODIndex)
	{
		FScopedTransaction Transaction(LOCTEXT("UpdateSkeletalMesh", "Update Skeletal Mesh"));

		FlushRenderingCommands();

		InSkeletalMesh->SetFlags(RF_Transactional);
		InSkeletalMesh->Modify();

		FReferenceSkeleton RefSkeleton;
		if (bHasBones)
		{
			FReferenceSkeletonModifier Modifier(RefSkeleton, InSkeletalMesh->GetSkeleton());
			for (const FPVMeshBone& Bone : Bones)
			{
				const FTransform ParentWorld = Bone.BoneParent == INDEX_NONE ? FTransform::Identity : Bones[Bone.BoneParent].BoneTransform;
				Modifier.Add(FMeshBoneInfo(Bone.BoneName, Bone.BoneName.ToString(), Bone.BoneParent),
					Bone.BoneTransform.GetRelativeTransform(ParentWorld));
			}
		}
		InSkeletalMesh->SetRefSkeleton(RefSkeleton);
		InSkeletalMesh->CalculateInvRefMatrices();

		if (InSkeletalMesh->GetNumSourceModels() == 0)
		{
			InSkeletalMesh->SetNumSourceModels(1);
		}
		if (InSkeletalMesh->GetLODInfo(0) == nullptr)
		{
			InSkeletalMesh->AddLODInfo();
		}

		FSkeletalMeshLODInfo& LODInfo = *InSkeletalMesh->GetLODInfo(0);
		LODInfo.ReductionSettings.NumOfTrianglesPercentage = 1.0f;
		LODInfo.ReductionSettings.MaxNumOfTriangles = TNumericLimits<uint32>::Max();
		LODInfo.ReductionSettings.MaxNumOfTrianglesPercentage = TNumericLimits<uint32>::Max();
		LODInfo.ReductionSettings.NumOfVertPercentage = 1.0f;
		LODInfo.ReductionSettings.MaxNumOfVerts = TNumericLimits<uint32>::Max();
		LODInfo.ReductionSettings.MaxNumOfVertsPercentage = TNumericLimits<uint32>::Max();
		LODInfo.ReductionSettings.MaxDeviationPercentage = 0.0f;

		FMeshDescription* MeshDescription = InSkeletalMesh->CreateMeshDescription(LODIndex);
		InSkeletalMesh->ModifyMeshDescription(LODIndex);

		FCopyToMeshOptions Options;
		Options.bCopyBones = true;
		CopyToMeshDescription(MeshDescription, Options);

		InSkeletalMesh->GetImportedModel()->LODModels.Add(new FSkeletalMeshLODModel);

		InSkeletalMesh->CommitMeshDescription(LODIndex);

		TArray<FSkeletalMaterial>& SkeletalMaterials = InSkeletalMesh->GetMaterials();
		SkeletalMaterials.Empty(UniqueMaterials.Num());
		for (const FSoftObjectPath& Material : UniqueMaterials)
		{
			FSkeletalMaterial SkeletalMaterial(Cast<UMaterialInterface>(Material.TryLoad()), Material.GetAssetFName());
			SkeletalMaterials.Emplace(MoveTemp(SkeletalMaterial));
		}

		InSkeletalMesh->InvalidateDeriveDataCacheGUID();
	}

	void FPVMeshBuffer::CopyToMeshDescription(FMeshDescription* InMeshDescription, const FCopyToMeshOptions Options)
	{
		if (Options.bForceEmpty)
		{
			InMeshDescription->Empty();
		}

		FMeshDescriptionBuilder Builder;
		Builder.SetMeshDescription(InMeshDescription);
		Builder.EnablePolyGroups();
		Builder.SetNumUVLayers(NumUVChannels);

		Builder.SuspendMeshDescriptionIndexing();

		FStaticMeshAttributes Attributes(*InMeshDescription);
		TVertexInstanceAttributesRef<FVector3f> InstanceNormals = Attributes.GetVertexInstanceNormals();
		TVertexInstanceAttributesRef<FVector4f> InstanceColors = Attributes.GetVertexInstanceColors();
		TVertexInstanceAttributesRef<FVector3f> InstanceTangents = Attributes.GetVertexInstanceTangents();
		TVertexInstanceAttributesRef<float> InstanceBinormalSigns = Attributes.GetVertexInstanceBinormalSigns();

		const int32 VertexOffset = InMeshDescription->Vertices().Num();
		const int32 VertexInstanceOffset = InMeshDescription->VertexInstances().Num();

		Builder.ReserveNewVertices(Vertices.Num());

		for (const FPVMeshVertex& Vertex : Vertices)
		{
			Builder.AppendVertex(Vertex.Position);
		}

		for (const FPVMeshVertexInstance& VertexInstance : VertexInstances)
		{
			const FVertexInstanceID VertexInstanceID = Builder.AppendInstance(FVertexID(VertexOffset + VertexInstance.ParentVertex));
			InstanceNormals.Set(VertexInstanceID, FVector3f(VertexInstance.Normal));
			InstanceTangents.Set(VertexInstanceID, FVector4f(VertexInstance.Tangent));
			InstanceBinormalSigns.Set(VertexInstanceID, SanitizeBinormalSign(VertexInstance.Tangent.W));
			InstanceColors.Set(VertexInstanceID, FVector4f(1.0f, 1.0f, 1.0f, 0.0f));
		}

		TArray<FUVID> ChannelUVIDs[MaxNumUVChannels];
		for (int32 ChannelIndex = 0; ChannelIndex < NumUVChannels; ++ChannelIndex)
		{
			const TArray<FVector2d>& UVChannel = UVs[ChannelIndex];
			ChannelUVIDs[ChannelIndex].SetNumUninitialized(UVChannel.Num());
			for (int32 UVIndex = 0; UVIndex < UVChannel.Num(); ++UVIndex)
			{
				ChannelUVIDs[ChannelIndex][UVIndex] = Builder.AppendUV(FVector2D(UVChannel[UVIndex]), ChannelIndex);
			}
		}

		TArray<FPolygonGroupID> PolygonGroupsIDs;
		PolygonGroupsIDs.Init(INDEX_NONE, NumMaterials());
		for (int32 MaterialIndex = 0; MaterialIndex < NumMaterials(); ++MaterialIndex)
		{
			PolygonGroupsIDs[MaterialIndex] = Builder.AppendPolygonGroup(UniqueMaterials[MaterialIndex].GetAssetFName());
		}

		for (const FPVMeshTriangle& Triangle : Triangles)
		{
			const FTriangleID TriangleID = Builder.AppendTriangle(
				FVertexInstanceID(VertexInstanceOffset + Triangle.VertexInstanceIndices.A),
				FVertexInstanceID(VertexInstanceOffset + Triangle.VertexInstanceIndices.B),
				FVertexInstanceID(VertexInstanceOffset + Triangle.VertexInstanceIndices.C),
				PolygonGroupsIDs[Triangle.MaterialID]
			);
			for (int32 ChannelIndex = 0; ChannelIndex < NumUVChannels; ++ChannelIndex)
			{
				const UE::Geometry::FIndex3i UVIndices = Triangle.UVIndices[ChannelIndex];
				if (!UVIndices.Contains(IndexConstants::InvalidID))
				{
					Builder.AppendUVTriangle(
						TriangleID,
						ChannelUVIDs[ChannelIndex][UVIndices.A],
						ChannelUVIDs[ChannelIndex][UVIndices.B],
						ChannelUVIDs[ChannelIndex][UVIndices.C],
						ChannelIndex
					);
				}
			}
		}

		if (bHasBones && Options.bCopyBones)
		{
			FSkeletalMeshAttributes SkeletalAttributes(*InMeshDescription);
			SkeletalAttributes.Register(true);
			const int32 BonesStart = SkeletalAttributes.GetNumBones();

			SkeletalAttributes.ReserveNewBones(Bones.Num());

			const FSkeletalMeshAttributes::FBoneNameAttributesRef BoneNames = SkeletalAttributes.GetBoneNames();
			const FSkeletalMeshAttributes::FBoneParentIndexAttributesRef BoneParentIndices = SkeletalAttributes.GetBoneParentIndices();
			const FSkeletalMeshAttributes::FBonePoseAttributesRef BonePoses = SkeletalAttributes.GetBonePoses();

			for (const FPVMeshBone& Bone : Bones)
			{
				const FBoneID BoneID = SkeletalAttributes.CreateBone();
				BoneNames.Set(BoneID, FName(Bone.BoneName));
				BoneParentIndices.Set(BoneID, Bone.BoneParent == INDEX_NONE ? INDEX_NONE : BonesStart + Bone.BoneParent);

				// Bone transforms are stored world-space; bone poses are parent-relative.
				const FTransform ParentWorld = Bone.BoneParent == INDEX_NONE ? FTransform::Identity : Bones[Bone.BoneParent].BoneTransform;
				BonePoses.Set(BoneID, Bone.BoneTransform.GetRelativeTransform(ParentWorld));
			}

			FSkinWeightsVertexAttributesRef VertexSkinWeights = SkeletalAttributes.GetVertexSkinWeights();
			for (int32 VertexIndex = 0; VertexIndex < Vertices.Num(); ++VertexIndex)
			{
				const FPVMeshVertex& Vertex = Vertices[VertexIndex];

				TStaticArray<UE::AnimationCore::FBoneWeight, 8> Weights = Vertex.Weights;
				for (int32 WeightIndex = 0; WeightIndex < Vertex.NumWeights; ++WeightIndex)
				{
					UE::AnimationCore::FBoneWeight& Weight = Weights[WeightIndex];
					Weight.SetBoneIndex(BonesStart + Weight.GetBoneIndex());
				}

				VertexSkinWeights.Set(
					FVertexID(VertexOffset + VertexIndex),
					TArrayView<const UE::AnimationCore::FBoneWeight>(Weights.GetData(), Vertex.NumWeights)
				);
			}
		}

		Builder.ResumeMeshDescriptionIndexing();
	}

	void FPVMeshBuffer::AppendFromMeshDescription(
		FMeshDescription* const InMeshDescription,
		const FAppendFromMeshOptions& Options
	)
	{
		check(InMeshDescription);
		check(Options.InstanceMaterials.Num() == 1);

		const FStaticMeshConstAttributes StaticAttributes(*InMeshDescription);

		const FTransform Transform = Options.GetTransform();
		const FQuat Rotation = Transform.GetRotation();
		const FVector InverseScale = FTransform::GetSafeScaleReciprocal(Transform.GetScale3D());

		// A mirroring transform reverses triangle orientation and swaps the handedness of the tangent frame.
		const bool bIsMirrored = Transform.GetDeterminant() < 0.0;
		const float BinormalSignScale = bIsMirrored ? -1.0f : 1.0f;
		const int32 Corner1 = bIsMirrored ? 2 : 1;
		const int32 Corner2 = bIsMirrored ? 1 : 2;

		const int32 SourceUVChannels = FMath::Min(InMeshDescription->GetNumUVElementChannels(), MaxNumUVChannels);
		NumUVChannels = FMath::Max(SourceUVChannels, NumUVChannels);

		const TVertexAttributesConstRef<FVector3f> VertexPositions = StaticAttributes.GetVertexPositions();
		const TVertexInstanceAttributesConstRef<FVector3f> VertexInstanceNormals = StaticAttributes.GetVertexInstanceNormals();
		const TVertexInstanceAttributesConstRef<FVector3f> VertexInstanceTangents = StaticAttributes.GetVertexInstanceTangents();
		const TVertexInstanceAttributesConstRef<float> VertexInstanceBinormalSigns = StaticAttributes.GetVertexInstanceBinormalSigns();
		const TVertexInstanceAttributesConstRef<FVertexID> VertexInstanceIDs = StaticAttributes.GetVertexInstanceVertexIndices();
		const TTriangleAttributesConstRef<FPolygonGroupID> TrianglePolygonGroups = StaticAttributes.GetTrianglePolygonGroupIndices();
		const TTriangleAttributesConstRef<TArrayView<FUVID>> TriangleUVIndices = StaticAttributes.GetTriangleUVIndices();
		const TTriangleAttributesConstRef<TArrayView<FVertexInstanceID>> TriangleVertexInstanceIDs = StaticAttributes.
			GetTriangleVertexInstanceIndices();

		const int32 VertexOffset = Vertices.Num();
		Vertices.SetNum(VertexOffset + InMeshDescription->Vertices().Num());
		const int32 VertexInstanceOffset = VertexInstances.Num();
		VertexInstances.SetNum(VertexInstanceOffset + InMeshDescription->VertexInstances().Num());
		const int32 TriangleOffset = Triangles.Num();
		Triangles.SetNum(TriangleOffset + InMeshDescription->Triangles().Num());

		TArray<TArray<int32>> UVIDToIndex;
		UVIDToIndex.SetNum(SourceUVChannels);
		for (int32 SourceChannelIndex = 0; SourceChannelIndex < SourceUVChannels; ++SourceChannelIndex)
		{
			const FUVArray& SourceUVElements = InMeshDescription->UVs(SourceChannelIndex);
			const TUVAttributesConstRef<FVector2f> SourceUVCoordinates = StaticAttributes.GetUVCoordinates(SourceChannelIndex);

			TArray<int32>& IDMap = UVIDToIndex[SourceChannelIndex];
			IDMap.SetNumUninitialized(SourceUVElements.GetArraySize());
			int32 UVOffset = UVs[SourceChannelIndex].Num();
			UVs[SourceChannelIndex].SetNum(UVOffset + SourceUVElements.Num());
			for (const FUVID UVID : SourceUVElements.GetElementIDs())
			{
				IDMap[UVID] = UVOffset;
				UVs[SourceChannelIndex][UVOffset++] = FVector2d(SourceUVCoordinates[UVID]);
			}
		}

		TArray<int32> VertexIDToIndex;
		VertexIDToIndex.SetNum(InMeshDescription->Vertices().GetArraySize());
		int32 VertexIdx = VertexOffset;
		for (const FVertexID VertexID : InMeshDescription->Vertices().GetElementIDs())
		{
			FPVMeshVertex& Vertex = Vertices[VertexIdx];
			Vertex.Position = Transform.TransformPosition(FVector3d(VertexPositions[VertexID]));
			Vertex.NumWeights = 0;
			VertexIDToIndex[VertexID] = VertexIdx++;
		}

		TArray<int32> VertexInstanceIDToIndex;
		VertexInstanceIDToIndex.SetNum(InMeshDescription->VertexInstances().GetArraySize());
		int32 VertexInstanceIdx = VertexInstanceOffset;
		for (const FVertexInstanceID VertexInstanceID : InMeshDescription->VertexInstances().GetElementIDs())
		{
			FPVMeshVertexInstance& Instance = VertexInstances[VertexInstanceIdx];
			Instance.Normal = TransformNormal(Rotation, InverseScale, VertexInstanceNormals[VertexInstanceID]);
			Instance.Tangent = Transform.TransformVector(FVector3d(VertexInstanceTangents[VertexInstanceID])).GetSafeNormal();
			Instance.Tangent.W = SanitizeBinormalSign(VertexInstanceBinormalSigns[VertexInstanceID]) * BinormalSignScale;
			Instance.ParentVertex = VertexIDToIndex[VertexInstanceIDs[VertexInstanceID]];
			VertexInstanceIDToIndex[VertexInstanceID] = VertexInstanceIdx++;
		}

		const TArray<FSoftObjectPath>& InstanceMaterials = Options.GetMaterials();
		TArray<int32> PolygonGroupToMaterialID;
		PolygonGroupToMaterialID.SetNum(InMeshDescription->PolygonGroups().GetArraySize());
		for (const FPolygonGroupID PolygonGroupID : InMeshDescription->PolygonGroups().GetElementIDs())
		{
			check(InstanceMaterials.IsValidIndex(PolygonGroupID));
			PolygonGroupToMaterialID[PolygonGroupID] = AddUniqueMaterial(InstanceMaterials[PolygonGroupID]);
		}

		int32 TriangleIdx = TriangleOffset;
		for (const FTriangleID TriangleID : InMeshDescription->Triangles().GetElementIDs())
		{
			const TArrayView<const FVertexInstanceID>& TriangleIndices = TriangleVertexInstanceIDs[TriangleID];
			check(TriangleIndices.Num() == 3);

			FPVMeshTriangle& Triangle = Triangles[TriangleIdx++];
			Triangle.VertexInstanceIndices = UE::Geometry::FIndex3i(
				VertexInstanceIDToIndex[TriangleIndices[0]],
				VertexInstanceIDToIndex[TriangleIndices[Corner1]],
				VertexInstanceIDToIndex[TriangleIndices[Corner2]]
			);
			Triangle.Indices = UE::Geometry::FIndex3i(
				VertexIDToIndex[VertexInstanceIDs[TriangleIndices[0]]],
				VertexIDToIndex[VertexInstanceIDs[TriangleIndices[Corner1]]],
				VertexIDToIndex[VertexInstanceIDs[TriangleIndices[Corner2]]]
			);
			Triangle.MaterialID = PolygonGroupToMaterialID[TrianglePolygonGroups[TriangleID]];
			const int32 NumChannels = FMath::Min(MaxNumUVChannels, TriangleUVIndices.GetNumChannels());
			for (int32 ChannelIndex = 0; ChannelIndex < NumChannels; ++ChannelIndex)
			{
				const TArrayView<const FUVID> UVIDs = TriangleUVIndices.Get(TriangleID, ChannelIndex);
				check(UVIDs.Num() == 3);
				Triangle.UVIndices[ChannelIndex] = UE::Geometry::FIndex3i(
					UVIDs[0] != IndexConstants::InvalidID ? UVIDToIndex[ChannelIndex][UVIDs[0]] : IndexConstants::InvalidID,
					UVIDs[Corner1] != IndexConstants::InvalidID ? UVIDToIndex[ChannelIndex][UVIDs[Corner1]] : IndexConstants::InvalidID,
					UVIDs[Corner2] != IndexConstants::InvalidID ? UVIDToIndex[ChannelIndex][UVIDs[Corner2]] : IndexConstants::InvalidID
				);
			}
			for (int32 ChannelIndex = NumChannels; ChannelIndex < MaxNumUVChannels; ++ChannelIndex)
			{
				Triangle.UVIndices[ChannelIndex] = UE::Geometry::FIndex3i::Invalid();
			}
		}

		if (bHasBones)
		{
			const FSkeletalMeshAttributesShared SkeletalAttributes(*InMeshDescription);
			const bool bSourceHasBones = SkeletalAttributes.HasBones() && SkeletalAttributes.GetNumBones() > 0;
			const int32 BoneOffset = Bones.Num();
			const int32 SearchLimit = BoneOffset;
			const int32 RootSnapshot = GetRootBoneIndex();
			constexpr int32 BoneParentsEntry = 0;

			const int32 NumBonesToAdd = GetNumBonesToAdd(bSourceHasBones, SkeletalAttributes.GetNumBones(), Options);
			if (NumBonesToAdd > 0)
			{
				Bones.SetNum(BoneOffset + NumBonesToAdd);
			}

			int32 VertexParentBoneIndex = INDEX_NONE;
			if (Options.bCopyBones && bSourceHasBones)
			{
				const TMeshAttributesConstRef<FBoneID, FName> BoneNames = SkeletalAttributes.GetBoneNames();
				const TMeshAttributesConstRef<FBoneID, int32> BoneParentIndices = SkeletalAttributes.GetBoneParentIndices();
				const TMeshAttributesConstRef<FBoneID, FTransform> BonePoses = SkeletalAttributes.GetBonePoses();

				int32 EffectiveRoot = RootSnapshot;
				int32 LocalIndex = 0;
				for (const FBoneID BoneID : SkeletalAttributes.Bones().GetElementIDs())
				{
					const int32 DstIndex = BoneOffset + LocalIndex++;
					FPVMeshBone& Bone = Bones[DstIndex];
					Bone.BoneName = *(Options.BoneNamePrefix + BoneNames[BoneID].ToString());

					const int32 SourceParent = BoneParentIndices[BoneID];
					const FTransform ParentWorld = SourceParent == INDEX_NONE ? Transform : Bones[BoneOffset + SourceParent].BoneTransform;
					Bone.BoneTransform = FTransform(BonePoses[BoneID]) * ParentWorld;

					if (SourceParent == INDEX_NONE)
					{
						Bone.BoneParent = ResolveRootParent(
							Options,
							EffectiveRoot,
							Bones,
							SearchLimit,
							Bone.BoneTransform.GetLocation(),
							BoneParentsEntry
						);
					}
					else
					{
						Bone.BoneParent = BoneOffset + SourceParent;
					}

					if (Bone.BoneParent == INDEX_NONE && EffectiveRoot == INDEX_NONE)
					{
						EffectiveRoot = DstIndex;
					}
				}

				const FSkinWeightsVertexAttributesConstRef SkinWeights = SkeletalAttributes.GetVertexSkinWeights();
				if (SkinWeights.IsValid())
				{
					for (const FVertexID VertexID : InMeshDescription->Vertices().GetElementIDs())
					{
						FPVMeshVertex& Vertex = Vertices[VertexIDToIndex[VertexID]];
						const FVertexBoneWeightsConst BoneWeights = SkinWeights.Get(VertexID);
						Vertex.NumWeights = FMath::Min(BoneWeights.Num(), 8);
						for (int32 Index = 0; Index < Vertex.NumWeights; ++Index)
						{
							UE::AnimationCore::FBoneWeight Weight = BoneWeights[Index];
							Weight.SetBoneIndex(BoneOffset + Weight.GetBoneIndex());
							Vertex.Weights[Index] = Weight;
						}
					}
				}
			}
			else if (Options.bCreateDefaultBoneHierarchy)
			{
				FPVMeshBone& Bone = Bones[BoneOffset];
				Bone.BoneName = *(Options.BoneNamePrefix + FString::Printf(TEXT("_%d"), BoneOffset));
				Bone.BoneParent = ResolveRootParent(Options, RootSnapshot, Bones, SearchLimit, Transform.GetLocation(), BoneParentsEntry);
				const FTransform ParentWorld = Bone.BoneParent == INDEX_NONE
					? Transform
					: Bones[Bone.BoneParent].BoneTransform;
				Bone.BoneTransform = ParentWorld;
				VertexParentBoneIndex = BoneOffset;
			}
			else
			{
				VertexParentBoneIndex = ResolveRootParent(Options, RootSnapshot, Bones, SearchLimit, Transform.GetLocation(), BoneParentsEntry);
			}

			if (!(Options.bCopyBones && bSourceHasBones) && VertexParentBoneIndex != INDEX_NONE)
			{
				for (const FVertexID VertexID : InMeshDescription->Vertices().GetElementIDs())
				{
					FPVMeshVertex& Vertex = Vertices[VertexIDToIndex[VertexID]];
					Vertex.NumWeights = 1;
					Vertex.Weights[0] = UE::AnimationCore::FBoneWeight(static_cast<FBoneIndexType>(VertexParentBoneIndex), 1.0f);
				}
			}
		}
	}

	void FPVMeshBuffer::AppendFromMeshDescriptions(
		const TArray<TSharedPtr<FMeshDescription>>& InMeshDescriptions,
		const FAppendFromMeshOptions& Options
	)
	{
		const int32 NumMeshes = InMeshDescriptions.Num();
		check(NumMeshes == Options.InstanceTransforms.Num());
		check(NumMeshes == Options.InstanceMaterials.Num());

		TArray<int32> VertexStart;
		VertexStart.SetNumUninitialized(NumMeshes);
		TArray<int32> VertexInstanceStart;
		VertexInstanceStart.SetNumUninitialized(NumMeshes);
		TArray<int32> TriangleStart;
		TriangleStart.SetNumUninitialized(NumMeshes);
		TArray<int32> BoneStart;
		BoneStart.SetNumUninitialized(NumMeshes);
		TArray<TStaticArray<int32, MaxNumUVChannels>> UVStart;
		UVStart.SetNumUninitialized(NumMeshes);

		TArray<TArray<int32>> PerMeshPolygonGroupToMaterialID;
		PerMeshPolygonGroupToMaterialID.SetNum(NumMeshes);

		const int32 InitialBoneCount = Bones.Num();
		const int32 RootSnapshot = GetRootBoneIndex();

		int32 VertexCount = Vertices.Num();
		int32 VertexInstanceCount = VertexInstances.Num();
		int32 TriangleCount = Triangles.Num();
		int32 BoneCount = InitialBoneCount;
		int32 UVCount[MaxNumUVChannels] = {};
		for (int32 ChannelIndex = 0; ChannelIndex < MaxNumUVChannels; ++ChannelIndex)
		{
			UVCount[ChannelIndex] = UVs[ChannelIndex].Num();
		}

		int32 TotalUVChannels = NumUVChannels;

		for (int32 MeshIndex = 0; MeshIndex < NumMeshes; ++MeshIndex)
		{
			const TSharedPtr<FMeshDescription>& MeshDescription = InMeshDescriptions[MeshIndex];
			if (!MeshDescription)
			{
				continue;
			}

			VertexStart[MeshIndex] = VertexCount;
			VertexInstanceStart[MeshIndex] = VertexInstanceCount;
			TriangleStart[MeshIndex] = TriangleCount;
			BoneStart[MeshIndex] = BoneCount;

			VertexCount += MeshDescription->Vertices().Num();
			VertexInstanceCount += MeshDescription->VertexInstances().Num();
			TriangleCount += MeshDescription->Triangles().Num();
			TotalUVChannels = FMath::Max(TotalUVChannels, MeshDescription->GetNumUVElementChannels());

			TArray<int32>& PolygonGroupToMaterialID = PerMeshPolygonGroupToMaterialID[MeshIndex];
			PolygonGroupToMaterialID.SetNum(MeshDescription->PolygonGroups().GetArraySize());
			const TArray<FSoftObjectPath>& InstanceMaterials = Options.GetMaterials(MeshIndex);
			for (const FPolygonGroupID PolygonGroupID : MeshDescription->PolygonGroups().GetElementIDs())
			{
				check(InstanceMaterials.IsValidIndex(PolygonGroupID));
				PolygonGroupToMaterialID[PolygonGroupID] = AddUniqueMaterial(InstanceMaterials[PolygonGroupID]);
			}

			if (bHasBones)
			{
				const FSkeletalMeshAttributesShared SkeletalAttributes(*MeshDescription);
				const bool bSourceHasBones = SkeletalAttributes.HasBones() && SkeletalAttributes.GetNumBones() > 0;
				BoneCount += GetNumBonesToAdd(bSourceHasBones, SkeletalAttributes.GetNumBones(), Options);
			}
		}

		NumUVChannels = FMath::Min(TotalUVChannels, MaxNumUVChannels);

		for (int32 MeshIndex = 0; MeshIndex < NumMeshes; ++MeshIndex)
		{
			const TSharedPtr<FMeshDescription>& MeshDescription = InMeshDescriptions[MeshIndex];
			if (!MeshDescription)
			{
				continue;
			}
			for (int32 ChannelIndex = 0; ChannelIndex < NumUVChannels; ++ChannelIndex)
			{
				UVStart[MeshIndex][ChannelIndex] = UVCount[ChannelIndex];
				UVCount[ChannelIndex] += ChannelIndex < MeshDescription->GetNumUVElementChannels() ? MeshDescription->UVs(ChannelIndex).Num() : 0;
			}
		}

		Vertices.SetNum(VertexCount);
		VertexInstances.SetNum(VertexInstanceCount);
		Triangles.SetNum(TriangleCount);
		for (int32 ChannelIndex = 0; ChannelIndex < NumUVChannels; ++ChannelIndex)
		{
			UVs[ChannelIndex].SetNum(UVCount[ChannelIndex]);
		}
		if (BoneCount > InitialBoneCount)
		{
			Bones.SetNum(BoneCount);
		}

		ParallelFor(
			NumMeshes,
			[&](const int32 MeshIndex)
				{
					const TSharedPtr<FMeshDescription>& MeshDescription = InMeshDescriptions[MeshIndex];
					if (!MeshDescription)
					{
						return;
					}

					const FTransform Transform = Options.GetTransform(MeshIndex);
					const FQuat Rotation = Transform.GetRotation();
					const FVector InverseScale = FTransform::GetSafeScaleReciprocal(Transform.GetScale3D());

					// A mirroring transform reverses triangle orientation and swaps the handedness of the tangent frame.
					const bool bIsMirrored = Transform.GetDeterminant() < 0.0;
					const float BinormalSignScale = bIsMirrored ? -1.0f : 1.0f;
					const int32 Corner1 = bIsMirrored ? 2 : 1;
					const int32 Corner2 = bIsMirrored ? 1 : 2;
					
					const FStaticMeshConstAttributes StaticAttributes(*MeshDescription);

					const TVertexAttributesConstRef<FVector3f> VertexPositions = StaticAttributes.GetVertexPositions();
					const TVertexInstanceAttributesConstRef<FVector3f> VertexInstanceNormals = StaticAttributes.GetVertexInstanceNormals();
					const TVertexInstanceAttributesConstRef<FVector3f> VertexInstanceTangents = StaticAttributes.GetVertexInstanceTangents();
					const TVertexInstanceAttributesConstRef<float> VertexInstanceBinormalSigns = StaticAttributes.GetVertexInstanceBinormalSigns();
					const TVertexInstanceAttributesConstRef<FVertexID> VertexInstanceIDs = StaticAttributes.GetVertexInstanceVertexIndices();
					const TTriangleAttributesConstRef<FPolygonGroupID> TrianglePolygonGroups = StaticAttributes.GetTrianglePolygonGroupIndices();
					const TTriangleAttributesConstRef<TArrayView<FUVID>> TriangleUVIndices = StaticAttributes.GetTriangleUVIndices();
					const TTriangleAttributesConstRef<TArrayView<FVertexInstanceID>> TriangleVertexInstanceIDs = StaticAttributes.
						GetTriangleVertexInstanceIndices();

					TArray<int32> VertexIDToIndex;
					VertexIDToIndex.SetNum(MeshDescription->Vertices().GetArraySize());
					int32 VertexIdx = VertexStart[MeshIndex];
					for (const FVertexID VertexID : MeshDescription->Vertices().GetElementIDs())
					{
						FPVMeshVertex& Vertex = Vertices[VertexIdx];
						Vertex.Position = Transform.TransformPosition(FVector3d(VertexPositions[VertexID]));
						Vertex.NumWeights = 0;
						VertexIDToIndex[VertexID] = VertexIdx++;
					}

					TArray<int32> VertexInstanceIDToIndex;
					VertexInstanceIDToIndex.SetNum(MeshDescription->VertexInstances().GetArraySize());
					int32 VertexInstanceIdx = VertexInstanceStart[MeshIndex];
					for (const FVertexInstanceID VertexInstanceID : MeshDescription->VertexInstances().GetElementIDs())
					{
						FPVMeshVertexInstance& Instance = VertexInstances[VertexInstanceIdx];
						Instance.Normal = TransformNormal(Rotation, InverseScale, VertexInstanceNormals[VertexInstanceID]);
						Instance.Tangent = Transform.TransformVector(FVector3d(VertexInstanceTangents[VertexInstanceID])).GetSafeNormal();
						Instance.Tangent.W = SanitizeBinormalSign(VertexInstanceBinormalSigns[VertexInstanceID]) * BinormalSignScale;
						Instance.ParentVertex = VertexIDToIndex[VertexInstanceIDs[VertexInstanceID]];
						VertexInstanceIDToIndex[VertexInstanceID] = VertexInstanceIdx++;
					}

					TArray<int32> UVIDToIndex[MaxNumUVChannels];
					const int32 NumChannels = FMath::Min(MaxNumUVChannels, MeshDescription->GetNumUVElementChannels());
					for (int32 SourceChannelIndex = 0; SourceChannelIndex < NumChannels; ++SourceChannelIndex)
					{
						const FUVArray& SourceUVElements = MeshDescription->UVs(SourceChannelIndex);
						const TUVAttributesConstRef<FVector2f> SourceUVCoordinates = StaticAttributes.GetUVCoordinates(SourceChannelIndex);

						TArray<int32>& IDMap = UVIDToIndex[SourceChannelIndex];
						IDMap.SetNumUninitialized(SourceUVElements.GetArraySize());
						int32 UVOffset = UVStart[MeshIndex][SourceChannelIndex];
						for (const FUVID UVID : SourceUVElements.GetElementIDs())
						{
							IDMap[UVID] = UVOffset;
							UVs[SourceChannelIndex][UVOffset++] = FVector2d(SourceUVCoordinates[UVID]);
						}
					}

					const TArray<int32>& PolygonGroupToMaterialID = PerMeshPolygonGroupToMaterialID[MeshIndex];

					int32 TriangleIdx = TriangleStart[MeshIndex];
					for (const FTriangleID TriangleID : MeshDescription->Triangles().GetElementIDs())
					{
						const TArrayView<const FVertexInstanceID>& TriangleIndices = TriangleVertexInstanceIDs[TriangleID];

						FPVMeshTriangle& Triangle = Triangles[TriangleIdx++];
						Triangle.VertexInstanceIndices = UE::Geometry::FIndex3i(
							VertexInstanceIDToIndex[TriangleIndices[0]],
							VertexInstanceIDToIndex[TriangleIndices[Corner1]],
							VertexInstanceIDToIndex[TriangleIndices[Corner2]]
						);
						Triangle.Indices = UE::Geometry::FIndex3i(
							VertexIDToIndex[VertexInstanceIDs[TriangleIndices[0]]],
							VertexIDToIndex[VertexInstanceIDs[TriangleIndices[Corner1]]],
							VertexIDToIndex[VertexInstanceIDs[TriangleIndices[Corner2]]]
						);

						Triangle.MaterialID = PolygonGroupToMaterialID[TrianglePolygonGroups[TriangleID]];
						const int32 NumTriangleUVChannels = FMath::Min(MaxNumUVChannels, TriangleUVIndices.GetNumChannels());
						for (int32 ChannelIndex = 0; ChannelIndex < NumTriangleUVChannels; ++ChannelIndex)
						{
							const TArrayView<const FUVID> UVIDs = TriangleUVIndices.Get(TriangleID, ChannelIndex);
							check(UVIDs.Num() == 3);
							Triangle.UVIndices[ChannelIndex] = UE::Geometry::FIndex3i(
								UVIDs[0] != IndexConstants::InvalidID ? UVIDToIndex[ChannelIndex][UVIDs[0]] : 0,
								UVIDs[Corner1] != IndexConstants::InvalidID ? UVIDToIndex[ChannelIndex][UVIDs[Corner1]] : 0,
								UVIDs[Corner2] != IndexConstants::InvalidID ? UVIDToIndex[ChannelIndex][UVIDs[Corner2]] : 0
							);
						}
						for (int32 ChannelIndex = NumTriangleUVChannels; ChannelIndex < MaxNumUVChannels; ++ChannelIndex)
						{
							Triangle.UVIndices[ChannelIndex] = UE::Geometry::FIndex3i::Invalid();
						}
					}

					if (bHasBones)
					{
						const FSkeletalMeshAttributesShared SkeletalAttributes(*MeshDescription);
						const bool bSourceHasBones = SkeletalAttributes.HasBones() && SkeletalAttributes.GetNumBones() > 0;
						const int32 BoneOffset = BoneStart[MeshIndex];

						int32 VertexParentBoneIndex = INDEX_NONE;
						if (Options.bCopyBones && bSourceHasBones)
						{
							const TMeshAttributesConstRef<FBoneID, FName> BoneNames = SkeletalAttributes.GetBoneNames();
							const TMeshAttributesConstRef<FBoneID, int32> BoneParentIndices = SkeletalAttributes.GetBoneParentIndices();
							const TMeshAttributesConstRef<FBoneID, FTransform> BonePoses = SkeletalAttributes.GetBonePoses();

							int32 EffectiveRoot = RootSnapshot;
							int32 LocalIndex = 0;
							for (const FBoneID BoneID : SkeletalAttributes.Bones().GetElementIDs())
							{
								const int32 DstIndex = BoneOffset + LocalIndex++;
								FPVMeshBone& Bone = Bones[DstIndex];
								Bone.BoneName = *(Options.BoneNamePrefix + BoneNames[BoneID].ToString());

								const int32 SourceParent = BoneParentIndices[BoneID];
								const FTransform ParentWorld = SourceParent == INDEX_NONE
									? Transform
									: Bones[BoneOffset + SourceParent].BoneTransform;
								Bone.BoneTransform = FTransform(BonePoses[BoneID]) * ParentWorld;

								if (SourceParent == INDEX_NONE)
								{
									Bone.BoneParent = ResolveRootParent(
										Options,
										EffectiveRoot,
										Bones,
										InitialBoneCount,
										Bone.BoneTransform.GetLocation(),
										MeshIndex
									);
								}
								else
								{
									Bone.BoneParent = BoneOffset + SourceParent;
								}

								if (Bone.BoneParent == INDEX_NONE && EffectiveRoot == INDEX_NONE)
								{
									EffectiveRoot = DstIndex;
								}
							}

							const FSkinWeightsVertexAttributesConstRef SkinWeights = SkeletalAttributes.GetVertexSkinWeights();
							if (SkinWeights.IsValid())
							{
								for (const FVertexID VertexID : MeshDescription->Vertices().GetElementIDs())
								{
									FPVMeshVertex& Vertex = Vertices[VertexIDToIndex[VertexID]];
									const FVertexBoneWeightsConst BoneWeights = SkinWeights.Get(VertexID);
									Vertex.NumWeights = FMath::Min(BoneWeights.Num(), 8);
									for (int32 Index = 0; Index < Vertex.NumWeights; ++Index)
									{
										UE::AnimationCore::FBoneWeight Weight = BoneWeights[Index];
										Weight.SetBoneIndex(BoneOffset + Weight.GetBoneIndex());
										Vertex.Weights[Index] = Weight;
									}
								}
							}
						}
						else if (Options.bCreateDefaultBoneHierarchy)
						{
							FPVMeshBone& Bone = Bones[BoneOffset];
							Bone.BoneName = *(Options.BoneNamePrefix + FString::Printf(TEXT("_%d"), BoneOffset));
							Bone.BoneParent = ResolveRootParent(Options, RootSnapshot, Bones, InitialBoneCount, Transform.GetLocation(), MeshIndex);
							const FTransform ParentWorld = Bone.BoneParent == INDEX_NONE
								? Transform
								: Bones[Bone.BoneParent].BoneTransform;
							Bone.BoneTransform = ParentWorld;
							VertexParentBoneIndex = BoneOffset;
						}
						else
						{
							VertexParentBoneIndex = ResolveRootParent(Options, RootSnapshot, Bones, InitialBoneCount, Transform.GetLocation(),
								MeshIndex);
						}

						if (!(Options.bCopyBones && bSourceHasBones) && VertexParentBoneIndex != INDEX_NONE)
						{
							for (const FVertexID VertexID : MeshDescription->Vertices().GetElementIDs())
							{
								FPVMeshVertex& Vertex = Vertices[VertexIDToIndex[VertexID]];
								Vertex.NumWeights = 1;
								Vertex.Weights[0] = UE::AnimationCore::FBoneWeight(static_cast<FBoneIndexType>(VertexParentBoneIndex), 1.0f);
							}
						}
					}
				}
		);
	}

	void FPVMeshBuffer::AppendFromGeometryCollection(
		const FGeometryCollection& InCollection,
		const FAppendFromMeshOptions& Options
	)
	{
		check(Options.InstanceMaterials.Num() == 1);

		const FTransform Transform = Options.GetTransform();
		const FQuat Rotation = Transform.GetRotation();
		const FVector InverseScale = FTransform::GetSafeScaleReciprocal(Transform.GetScale3D());

		const int32 NumVerts = InCollection.Vertex.Num();
		const int32 NumFaces = InCollection.Indices.Num();
		const int32 NumTransforms = InCollection.Transform.Num();

		const bool bSourceHasBones = NumTransforms > 0 && InCollection.BoneMap.Num() == NumVerts;

		const int32 VertexOffset = Vertices.Num();
		const int32 VertexInstanceOffset = VertexInstances.Num();
		int32 UVOffsets[MaxNumUVChannels];

		NumUVChannels = FMath::Min(FMath::Max(InCollection.NumUVLayers(), NumUVChannels), MaxNumUVChannels);
		for (int32 ChannelIndex = 0; ChannelIndex < NumUVChannels; ++ChannelIndex)
		{
			UVOffsets[ChannelIndex] = UVs[ChannelIndex].Num();
			UVs[ChannelIndex].SetNum(UVOffsets[ChannelIndex] + NumVerts);
		}

		const int32 TriangleOffset = Triangles.Num();
		const int32 BoneOffset = Bones.Num();

		Vertices.SetNum(VertexOffset + NumVerts);
		VertexInstances.SetNum(VertexInstanceOffset + NumVerts);
		Triangles.SetNum(TriangleOffset + NumFaces);

		ParallelFor(NumVerts, [&](const int32 VertexIndex)
			{
				FPVMeshVertex& Vertex = Vertices[VertexOffset + VertexIndex];
				Vertex.Position = Transform.TransformPosition(FVector3d(InCollection.Vertex[VertexIndex]));
				Vertex.NumWeights = 0;

				FPVMeshVertexInstance& Instance = VertexInstances[VertexInstanceOffset + VertexIndex];
				Instance.ParentVertex = VertexOffset + VertexIndex;
				Instance.Normal = TransformNormal(Rotation, InverseScale, InCollection.Normal[VertexIndex]);
				Instance.Tangent = Transform.TransformVector(FVector3d(InCollection.TangentU[VertexIndex])).GetSafeNormal();
				Instance.Tangent.W = 1.0f;
			}
		);

		ParallelFor(NumUVChannels, [&](const int32 UVChannelIndex)
			{
				TArray<FVector2d>& UVChannel = GetUVs(UVChannelIndex);
				if (const TManagedArray<FVector2f>* const CurrentUVLayer = InCollection.FindUVLayer(UVChannelIndex))
				{
					for (int32 Index = 0; Index < NumVerts; ++Index)
					{
						UVChannel[UVOffsets[UVChannelIndex] + Index] = FVector2d((*CurrentUVLayer)[Index]);
					}
				}
				else
				{
					for (int32 Index = 0; Index < NumVerts; ++Index)
					{
						UVChannel[UVOffsets[UVChannelIndex] + Index] = FVector2d::ZeroVector;
					}
				}
			}
		);

		const TArray<FSoftObjectPath>& InstanceMaterials = Options.GetMaterials();
		TArray<int32> SourceMaterialToGlobalID;
		SourceMaterialToGlobalID.SetNum(InstanceMaterials.Num());
		for (int32 SourceMaterialID = 0; SourceMaterialID < InstanceMaterials.Num(); ++SourceMaterialID)
		{
			SourceMaterialToGlobalID[SourceMaterialID] = AddUniqueMaterial(InstanceMaterials[SourceMaterialID]);
		}

		ParallelFor(NumFaces, [&](const int32 FaceIndex)
			{
				const FIntVector& Face = InCollection.Indices[FaceIndex];

				const int32 FaceMaterialID = InCollection.MaterialID[FaceIndex] == INDEX_NONE ? 0 : InCollection.MaterialID[FaceIndex];
				check(SourceMaterialToGlobalID.IsValidIndex(FaceMaterialID));

				FPVMeshTriangle& Triangle = Triangles[TriangleOffset + FaceIndex];
				Triangle.Indices = UE::Geometry::FIndex3i(
					VertexOffset + Face.X,
					VertexOffset + Face.Y,
					VertexOffset + Face.Z
				);
				Triangle.VertexInstanceIndices = UE::Geometry::FIndex3i(
					VertexInstanceOffset + Face.X,
					VertexInstanceOffset + Face.Y,
					VertexInstanceOffset + Face.Z
				);

				for (int32 UVChannelIndex = 0; UVChannelIndex < NumUVChannels; ++UVChannelIndex)
				{
					Triangle.UVIndices[UVChannelIndex] = UE::Geometry::FIndex3i(
						UVOffsets[UVChannelIndex] + Face.X,
						UVOffsets[UVChannelIndex] + Face.Y,
						UVOffsets[UVChannelIndex] + Face.Z
					);
				}

				Triangle.MaterialID = SourceMaterialToGlobalID[FaceMaterialID];
			}
		);

		if (bHasBones)
		{
			const int32 SearchLimit = BoneOffset;
			const int32 RootSnapshot = GetRootBoneIndex();
			constexpr int32 BoneParentsEntry = 0;

			const int32 NumBonesToAdd = GetNumBonesToAdd(bSourceHasBones, NumTransforms, Options);
			if (NumBonesToAdd > 0)
			{
				Bones.SetNum(BoneOffset + NumBonesToAdd);
			}

			int32 VertexParentBoneIndex = INDEX_NONE;
			if (Options.bCopyBones && bSourceHasBones)
			{
				// GeometryCollection bone transforms are parent-relative; accumulate to world.
				TArray<FTransform> GlobalTransforms;
				GeometryCollectionAlgo::GlobalMatrices(InCollection.Transform, InCollection.Parent, GlobalTransforms);

				int32 EffectiveRoot = RootSnapshot;
				for (int32 BoneIndex = 0; BoneIndex < NumTransforms; ++BoneIndex)
				{
					const int32 DstIndex = BoneOffset + BoneIndex;
					FPVMeshBone& Bone = Bones[DstIndex];
					Bone.BoneName = *(Options.BoneNamePrefix + InCollection.BoneName[BoneIndex]);
					Bone.BoneTransform = GlobalTransforms[BoneIndex] * Transform;

					const int32 SourceParent = InCollection.Parent[BoneIndex];
					if (SourceParent == INDEX_NONE)
					{
						Bone.BoneParent = ResolveRootParent(
							Options,
							EffectiveRoot,
							Bones,
							SearchLimit,
							Bone.BoneTransform.GetLocation(),
							BoneParentsEntry
						);
					}
					else
					{
						Bone.BoneParent = BoneOffset + SourceParent;
					}

					if (Bone.BoneParent == INDEX_NONE && EffectiveRoot == INDEX_NONE)
					{
						EffectiveRoot = DstIndex;
					}
				}

				for (int32 Index = 0; Index < NumVerts; ++Index)
				{
					FPVMeshVertex& Vertex = Vertices[VertexOffset + Index];
					Vertex.NumWeights = 1;
					Vertex.Weights[0] = UE::AnimationCore::FBoneWeight(static_cast<FBoneIndexType>(BoneOffset + InCollection.BoneMap[Index]), 1.0f);
				}
			}
			else if (Options.bCreateDefaultBoneHierarchy)
			{
				FPVMeshBone& Bone = Bones[BoneOffset];
				Bone.BoneName = *(Options.BoneNamePrefix + FString::Printf(TEXT("_%d"), BoneOffset));
				Bone.BoneTransform = Transform;
				Bone.BoneParent = ResolveRootParent(Options, RootSnapshot, Bones, SearchLimit, Transform.GetLocation(), BoneParentsEntry);
				VertexParentBoneIndex = BoneOffset;
			}
			else
			{
				VertexParentBoneIndex = FindClosestBoneIndex(Bones, SearchLimit, Transform.GetLocation());
			}

			if (!(Options.bCopyBones && bSourceHasBones) && VertexParentBoneIndex != INDEX_NONE)
			{
				for (int32 Index = 0; Index < NumVerts; ++Index)
				{
					FPVMeshVertex& Vertex = Vertices[VertexOffset + Index];
					Vertex.NumWeights = 1;
					Vertex.Weights[0] = UE::AnimationCore::FBoneWeight(static_cast<FBoneIndexType>(VertexParentBoneIndex), 1.0f);
				}
			}
		}
	}

	void FPVMeshBuffer::SetNumVertices(const int32 NumVertices)
	{
		Vertices.SetNum(NumVertices);
	}

	void FPVMeshBuffer::SetNumTriangles(const int32 NumTriangles)
	{
		Triangles.SetNum(NumTriangles);
	}

	void FPVMeshBuffer::SetNumVertexInstances(const int32 NumVertexInstances)
	{
		VertexInstances.SetNum(NumVertexInstances);
	}

	void FPVMeshBuffer::SetNumBones(const int32 NumBones)
	{
		bHasBones = NumBones > 0;
		Bones.SetNum(NumBones);
	}

	void FPVMeshBuffer::SetBufferSizes(
		const int32 NumVertices,
		const int32 NumTriangles,
		const int32 NumVertexInstances,
		const int32 NumBones
	)
	{
		if (NumVertices > 0)
		{
			SetNumVertices(NumVertices);
		}
		if (NumTriangles > 0)
		{
			SetNumTriangles(NumTriangles);
		}
		if (NumVertexInstances > 0)
		{
			SetNumVertexInstances(NumVertexInstances);
		}
		if (NumBones > 0)
		{
			SetNumBones(NumBones);
		}
	}

	const TArray<FPVMeshVertex>& FPVMeshBuffer::GetVertices()
	{
		return Vertices;
	}

	const TArray<FPVMeshVertexInstance>& FPVMeshBuffer::GetVertexInstances()
	{
		return VertexInstances;
	}

	const TArray<FPVMeshTriangle>& FPVMeshBuffer::GetTriangles()
	{
		return Triangles;
	}

	const TArray<FPVMeshBone>& FPVMeshBuffer::GetBones()
	{
		return Bones;
	}

	int32 FPVMeshBuffer::NumVertices() const
	{
		return Vertices.Num();
	}

	int32 FPVMeshBuffer::NumTriangles() const
	{
		return Triangles.Num();
	}

	int32 FPVMeshBuffer::NumVertexInstances() const
	{
		return VertexInstances.Num();
	}

	int32 FPVMeshBuffer::NumBones() const
	{
		return Bones.Num();
	}

	int32 FPVMeshBuffer::NumMaterials() const
	{
		return UniqueMaterials.Num();
	}

	const TArray<FSoftObjectPath>& FPVMeshBuffer::GetUniqueMaterials() const
	{
		return UniqueMaterials;
	}

	int32 FPVMeshBuffer::AddUniqueMaterial(const FSoftObjectPath& Material)
	{
		return UniqueMaterials.AddUnique(Material);
	}

	int32 FPVMeshBuffer::GetNumUVChannels()
	{
		return NumUVChannels;
	}

	void FPVMeshBuffer::SetNumUVChannels(const int32 InNumUVChannels)
	{
		NumUVChannels = FMath::Clamp(InNumUVChannels, 0, MaxNumUVChannels);
	}

	TArray<FVector2d>& FPVMeshBuffer::GetUVs(int32 Index)
	{
		check(Index >=0 && Index < NumUVChannels);
		return UVs[Index];
	}

	void FPVMeshBuffer::SetVertexPosition(const int32 Index, const FVector3d& Position)
	{
		Vertices[Index].Position = Position;
	}

	void FPVMeshBuffer::SetVertexBoneWeights(const int32 Index, const TArrayView<const UE::AnimationCore::FBoneWeight> InWeights)
	{
		FPVMeshVertex& Vertex = Vertices[Index];
		Vertex.NumWeights = FMath::Min(InWeights.Num(), 8);
		for (int32 i = 0; i < Vertex.NumWeights; ++i)
		{
			Vertex.Weights[i] = CopyTemp(InWeights[i]);
		}
	}

	void FPVMeshBuffer::SetVertex(const int32 Index, const FPVMeshVertex& Vertex)
	{
		Vertices[Index] = Vertex;
	}

	void FPVMeshBuffer::SetVertexInstanceNormal(const int32 Index, const FVector3d& Normal)
	{
		VertexInstances[Index].Normal = Normal;
	}

	void FPVMeshBuffer::SetVertexInstanceParent(const int32 Index, const int32 ParentVertexIndex)
	{
		VertexInstances[Index].ParentVertex = ParentVertexIndex;
	}

	void FPVMeshBuffer::SetVertexInstance(const int32 Index, const FPVMeshVertexInstance& Instance)
	{
		VertexInstances[Index] = Instance;
	}

	void FPVMeshBuffer::SetTriangleVertexInstances(const int32 Index, const UE::Geometry::FIndex3i& VertexInstanceIndices)
	{
		Triangles[Index].VertexInstanceIndices = VertexInstanceIndices;
	}

	void FPVMeshBuffer::SetTriangleVertices(const int32 Index, const UE::Geometry::FIndex3i& VertexIndices)
	{
		Triangles[Index].Indices = VertexIndices;
	}

	void FPVMeshBuffer::SetTriangleMaterialID(const int32 Index, const int32 MaterialID)
	{
		check(UniqueMaterials.IsValidIndex(MaterialID));
		Triangles[Index].MaterialID = MaterialID;
	}

	void FPVMeshBuffer::SetTriangle(const int32 Index, const FPVMeshTriangle& Triangle)
	{
		check(UniqueMaterials.IsValidIndex(Triangle.MaterialID));
		Triangles[Index] = Triangle;
	}

	void FPVMeshBuffer::SetBoneName(const int32 Index, const FStringView Name)
	{
		Bones[Index].BoneName = Name.GetData();
	}

	void FPVMeshBuffer::SetBoneParent(const int32 Index, const int32 ParentBoneIndex)
	{
		Bones[Index].BoneParent = ParentBoneIndex;
	}

	void FPVMeshBuffer::SetBoneTransform(const int32 Index, const FTransform& Transform)
	{
		Bones[Index].BoneTransform = Transform;
	}

	void FPVMeshBuffer::SetBone(const int32 Index, const FPVMeshBone& Bone)
	{
		Bones[Index] = Bone;
	}

	void FPVMeshBuffer::EnableBones(const bool bCreateDefaultRootBone)
	{
		bHasBones = true;
		if (bCreateDefaultRootBone)
		{
			Bones.SetNum(1);
			Bones[0] = FPVMeshBone{TEXT("Root"), INDEX_NONE, FTransform::Identity};
			// Assign all vertices to the root bone
			for (FPVMeshVertex& Vertex : Vertices)
			{
				Vertex.NumWeights = 1;
				Vertex.Weights[0] = UE::AnimationCore::FBoneWeight(0, 1.0f);
			}
		}
	}

	void FPVMeshBuffer::DisableBones()
	{
		bHasBones = false;
		Bones.Reset();
	}

	int32 FPVMeshBuffer::GetRootBoneIndex()
	{
		int RootBoneIndex = INDEX_NONE;
		for (int32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
		{
			if (Bones[BoneIndex].BoneParent == INDEX_NONE)
			{
				RootBoneIndex = BoneIndex;
				break;
			}
		}
		return RootBoneIndex;
	}
}
#undef LOCTEXT_NAMESPACE
