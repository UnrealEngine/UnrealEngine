// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "Exporter/PVExportHelper.h"

#include "DynamicWindImportData.h"
#include "MaterialDomain.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "ProceduralVegetationModule.h"
#include "StaticMeshOperations.h"
#include "StaticMeshResources.h"
#include "UDynamicMesh.h"
#include "Utils/PVAttributes.h"

#include "Animation/Skeleton.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"

#include "AssetUtils/MeshDescriptionUtil.h"

#include "ConversionUtils/SceneComponentToDynamicMesh.h"

#include "DynamicMesh/DynamicVertexSkinWeightsAttribute.h"
#include "DynamicMesh/MeshTransforms.h"

#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"

#include "Exporter/PVAssetHelpers.h"

#include "Facades/PVBoneFacade.h"
#include "Facades/PVBranchFacade.h"
#include "Helpers/PVAttributesHelper.h"
#include "Facades/PVPlantFacade.h"
#include "Facades/PVPointFacade.h"

#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/Facades/CollectionConstraintOverrideFacade.h"

#include "Helpers/PVUtilities.h"

#include "Materials/Material.h"

#include "Misc/Paths.h"

#include "Params/PVExportParams.h"

#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"

#define LOCTEXT_NAMESPACE "PVExportHelper"

namespace PV::Export::Internal
{
	FString ResolveGeneratedMeshParentPath(const FString& FoliageInstancePackagePath, const FString& ExportMeshPackageName)
	{
		const FString LongFoliagePackagePath = FPackageName::GetLongPackagePath(FoliageInstancePackagePath);

		if (!Utilities::IsEngineContentPath(FoliageInstancePackagePath))
		{
			return LongFoliagePackagePath;
		}

		const FString ExportParent = FPackageName::GetLongPackagePath(ExportMeshPackageName);
		const FString ExportShortName = FPackageName::GetShortName(ExportMeshPackageName);

		FString RelativeEngineDir = LongFoliagePackagePath;
		RelativeEngineDir.RemoveFromStart(TEXT("/"));

		return FPaths::Combine(ExportParent, ExportShortName + TEXT("_NaniteParts"), RelativeEngineDir);
	}

	TArray<FSoftObjectPath> GetMaterialsFromCollection(const FGeometryCollection& Collection)
	{
		TObjectPtr<UMaterialInterface> DefaultMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
		if (!DefaultMaterial)
		{
			DefaultMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial"));
		}
		check(DefaultMaterial);

		const TManagedArray<FString>* MaterialsArray = Collection.FindAttribute<FString>("MaterialPath", FGeometryCollection::MaterialGroup);
		TArray<FSoftObjectPath> Materials;
		if (MaterialsArray)
		{
			for (const FString& MaterialPath : *MaterialsArray)
			{
				if (const TObjectPtr<UMaterialInterface> Material = LoadObject<UMaterialInterface>(nullptr, *MaterialPath, {},
					LOAD_NoWarn | LOAD_Quiet))
				{
					Materials.Add(Material);
				}
				else
				{
					Materials.Add(DefaultMaterial);
				}
			}
		}

		// Fill with default material for missing materials
		const int32* MaxMaterialIDPtr = Algo::MaxElement(Collection.MaterialID);
		const int32 MaxMaterialID = (MaxMaterialIDPtr == nullptr || *MaxMaterialIDPtr == INDEX_NONE) ? 0 : *MaxMaterialIDPtr;
		for (int32 MaterialIndex = Materials.Num(); MaterialIndex <= MaxMaterialID; ++MaterialIndex)
		{
			Materials.Add(DefaultMaterial);
		}
		return Materials;
	}

	TSharedPtr<FMeshDescription> GetMeshDescriptionFromMesh(const TObjectPtr<UObject> MeshObject, TArray<FSoftObjectPath>& Materials)
	{
		if (!MeshObject)
		{
			return nullptr;
		}

		FMeshBuildSettings TempBuildSettings;

		TSharedPtr<FMeshDescription> MeshDescription = MakeShared<FMeshDescription>();
		if (const TObjectPtr<UStaticMesh> StaticMesh = Cast<UStaticMesh>(MeshObject))
		{
			if (StaticMesh->IsNaniteEnabled() && StaticMesh->IsHiResMeshDescriptionValid())
			{
				TempBuildSettings = StaticMesh->GetHiResSourceModel().BuildSettings;
				StaticMesh->CloneHiResMeshDescription(*MeshDescription);
			}
			else if (StaticMesh->IsMeshDescriptionValid(0))
			{
				TempBuildSettings = StaticMesh->GetSourceModel(0).BuildSettings;
				StaticMesh->CloneMeshDescription(0, *MeshDescription);
			}
			if (MeshDescription)
			{
				for (const FStaticMaterial& StaticMaterial : StaticMesh->GetStaticMaterials())
				{
					Materials.Add(StaticMaterial.MaterialInterface);
				}
			}
		}
		else if (const TObjectPtr<USkeletalMesh> SkeletalMesh = Cast<USkeletalMesh>(MeshObject))
		{
			if (SkeletalMesh->IsValidLODIndex(0))
			{
				const FSkeletalMeshBuildSettings& SkeletalBuildSettings = SkeletalMesh->GetSourceModel(0).BuildSettings;
				TempBuildSettings.bRecomputeNormals = SkeletalBuildSettings.bRecomputeNormals;
				TempBuildSettings.bRecomputeTangents = SkeletalBuildSettings.bRecomputeTangents;
				TempBuildSettings.bUseMikkTSpace = SkeletalBuildSettings.bUseMikkTSpace;
				TempBuildSettings.bComputeWeightedNormals = SkeletalBuildSettings.bComputeWeightedNormals;
				TempBuildSettings.bRemoveDegenerates = SkeletalBuildSettings.bRemoveDegenerates;
				SkeletalMesh->CloneMeshDescription(0, *MeshDescription);
			}
			if (MeshDescription)
			{
				for (const FSkeletalMaterial& SkeletalMaterial : SkeletalMesh->GetMaterials())
				{
					Materials.Add(SkeletalMaterial.MaterialInterface);
				}
			}
		}

		UE::MeshDescription::InitializeAutoGeneratedAttributes(*MeshDescription, &TempBuildSettings);

		return MeshDescription;
	}

	bool GetFoliageInstances(
		const FManagedArrayCollection& InCollection,
		TArray<FSoftObjectPath>& OutFoliagePaths,
		TArray<TArray<FTransform>>& OutInstanceTransforms,
		const TArray<Facades::FBoneNode>* const InBones,
		TArray<TArray<int32>>* OutInstancesParentBones
	)
	{
		const Facades::FFoliageFacade FoliageFacade(InCollection);
		const FFoliageNameAttributeConstView FoliageNames = FFoliageNameAttribute::FindAttribute(InCollection);
		const FFoliageNameIDAttributeConstView FoliageNameID = FFoliageNameIDAttribute::FindAttribute(InCollection);
		if (!FoliageNames.IsValid() || !FoliageNameID.IsValid())
		{
			return false;
		}

		const FFoliageBranchIDAttributeConstView FoliageBranchID = FFoliageBranchIDAttribute::FindAttribute(InCollection);
		const FFoliageLengthFromRootAttributeConstView FoliageLengthFromRoot = FFoliageLengthFromRootAttribute::FindAttribute(InCollection);

		const FPointLengthFromRootAttributeConstView PointLengthFromRoot = FPointLengthFromRootAttribute::FindAttribute(InCollection);
		if (InBones != nullptr && OutInstancesParentBones != nullptr
			&& (!FoliageBranchID.IsValid() || !FoliageLengthFromRoot.IsValid() || !PointLengthFromRoot.IsValid()))
		{
			return false;
		}

		OutFoliagePaths.Reserve(FoliageNames.Num());
		OutInstanceTransforms.Reserve(FoliageNames.Num());
		if (OutInstancesParentBones)
		{
			OutInstancesParentBones->Reserve(FoliageNames.Num());
		}

		// Instances that resolve no bone still need an entry, so that the parent bones stay parallel with
		// the transforms; callers index the two in lockstep.
		const int32 FallbackParentBone = (InBones && !InBones->IsEmpty()) ? (*InBones)[0].BoneIndex : INDEX_NONE;

		for (int32 FoliageIndex = 0; FoliageIndex < FoliageNames.Num(); ++FoliageIndex)
		{
			TObjectPtr<UObject> MeshObject = LoadObject<UObject>(nullptr, *FoliageNames[FoliageIndex], {}, LOAD_NoWarn | LOAD_Quiet);
			if (MeshObject == nullptr || !(MeshObject->IsA<UStaticMesh>() || MeshObject->IsA<USkeletalMesh>()))
			{
				continue;
			}
			
			OutFoliagePaths.Add(MeshObject);
			TArray<FTransform> InstanceTransforms;
			TArray<int32> ParentBones;
			for (int32 FoliageInstanceIndex = 0; FoliageInstanceIndex < FoliageNameID.Num(); ++FoliageInstanceIndex)
			{
				if (FoliageIndex != FoliageNameID[FoliageInstanceIndex])
				{
					continue;
				}

				const FTransform Transform = FoliageFacade.GetFoliageTransform(FoliageInstanceIndex);
				if (FMath::Abs(Transform.GetScale3D().X) <= UE_KINDA_SMALL_NUMBER)
				{
					continue;
				}
				InstanceTransforms.Add(Transform);

				if (InBones && OutInstancesParentBones)
				{
					const int32 BranchIndex = FoliageBranchID[FoliageInstanceIndex];
					const float FoliageLFR = FoliageLengthFromRoot[FoliageInstanceIndex];
					bool bBoneIDAssigned = false;

					bool bGreaterThanLastPoint = false;
					int32 LastBoneIndex = INDEX_NONE;

					for (int32 BoneIndex = 0; BoneIndex < InBones->Num(); ++BoneIndex)
					{
						const Facades::FBoneNode& Bone = (*InBones)[BoneIndex];
						if (Bone.BranchIndex != BranchIndex || Bone.PointIndex == INDEX_NONE)
						{
							continue;
						}

						bGreaterThanLastPoint = false;

						if (FoliageLFR < PointLengthFromRoot[Bone.PointIndex])
						{
							if (Bone.ParentBoneIndex != INDEX_NONE)
							{
								const int32 ParentPointIndex = (*InBones)[Bone.ParentBoneIndex].PointIndex;
								if (PointLengthFromRoot.IsValidIndex(ParentPointIndex) && FoliageLFR >= PointLengthFromRoot[ParentPointIndex])
								{
									ParentBones.Add(Bone.ParentBoneIndex);
									bBoneIDAssigned = true;
									break;
								}
							}
							else
							{
								ParentBones.Add(BoneIndex);
								bBoneIDAssigned = true;
								break;
							}
						}
						else
						{
							bGreaterThanLastPoint = true;
							LastBoneIndex = BoneIndex;
						}
					}
					if (bGreaterThanLastPoint && LastBoneIndex != INDEX_NONE)
					{
						ParentBones.Add(LastBoneIndex);
						bBoneIDAssigned = true;
					}

					if (!bBoneIDAssigned)
					{
						float MinBoneDistance = TNumericLimits<float>::Max();
						int32 AssignedBoneIndex = INDEX_NONE;
						for (int32 BoneIndex = 0; BoneIndex < InBones->Num(); ++BoneIndex)
						{
							const Facades::FBoneNode& Bone = (*InBones)[BoneIndex];
							const double Distance = FVector::Dist(Bone.AbsolutePosition, Transform.GetLocation());
							if (Distance <= MinBoneDistance)
							{
								MinBoneDistance = Distance;
								AssignedBoneIndex = BoneIndex;
							}
						}
						if (AssignedBoneIndex != INDEX_NONE)
						{
							ParentBones.Add(AssignedBoneIndex);
						}
						else
						{
							ParentBones.Add(FallbackParentBone);
							UE_LOGF(LogProceduralVegetation, Error, "No Bone could be assigned to Foliage Instance %d",
								FoliageInstanceIndex);
						}
					}
				}
			}
			OutInstanceTransforms.Add(MoveTemp(InstanceTransforms));
			if (OutInstancesParentBones)
			{
				OutInstancesParentBones->Add(MoveTemp(ParentBones));
			}
		}

		return true;
	}

	TArray<UE::AnimationCore::FBoneWeights> GetVertexBoneWeights(
		const FManagedArrayCollection& InCollection,
		const TArray<Facades::FBoneNode>& InBones,
		const float BlendStiffness
	)
	{
		using namespace UE::AnimationCore;
		
		constexpr int32 MaxBoneCount = 2;

		const PV::FVerticesBranchIdsAttributeConstView VertexBranchIds = PV::FVerticesBranchIdsAttribute::GetAttribute(InCollection);
		const PV::FVerticesBranchPointIdsAttributeConstView VertexBranchPointIds = PV::FVerticesBranchPointIdsAttribute::GetAttribute(InCollection);

		const int32 NumVertices = InCollection.NumElements(FGeometryCollection::VerticesGroup);

		const FBranchPointsAttributeConstView BranchPoints = FBranchPointsAttribute::GetAttribute(InCollection);
		const FPointLengthFromRootAttributeConstView PointLengthFromRoot = FPointLengthFromRootAttribute::GetAttribute(InCollection);

		const int32 NumBranches = BranchPoints.Num();

		FBoneWeightsSettings Settings;
		Settings.SetNormalizeType(EBoneWeightNormalizeType::Always);
		Settings.SetMaxWeightCount(MaxBoneCount);

		// Candidate bones for a point are its own branch's bones, sorted by LFR. The chain is not
		// followed across branch boundaries; cross-branch junctions are handled by clamping below.
		TArray<TArray<int32>> BonesPerBranch;
		BonesPerBranch.SetNum(NumBranches);
		for (int32 BoneIndex = 0; BoneIndex < InBones.Num(); ++BoneIndex)
		{
			const Facades::FBoneNode& Bone = InBones[BoneIndex];
			if (PointLengthFromRoot.IsValidIndex(Bone.PointIndex) && BonesPerBranch.IsValidIndex(Bone.BranchIndex))
			{
				BonesPerBranch[Bone.BranchIndex].Add(BoneIndex);
			}
		}
		for (TArray<int32>& BranchBones : BonesPerBranch)
		{
			BranchBones.Sort([&](int32 A, int32 B)
				{
					return PointLengthFromRoot[InBones[A].PointIndex] < PointLengthFromRoot[InBones[B].PointIndex];
				});
		}

		// A bone drives the segment from its own point up to its child's point, so anchor each bone
		// at that segment's midpoint (not at its joint). Bracketing points between consecutive
		// anchors puts a bone's peak influence in the middle of its segment and only ~half at the
		// joints, so rotating a bone barely affects vertices below it.
		TArray<TArray<float>> AnchorPerBranch;
		AnchorPerBranch.SetNum(NumBranches);
		for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
		{
			const TArray<int32>& Bones = BonesPerBranch[BranchIndex];
			TArray<float>& Anchors = AnchorPerBranch[BranchIndex];
			Anchors.SetNumUninitialized(Bones.Num());
			if (Bones.IsEmpty())
			{
				continue;
			}

			// A branch with no points has no tip length, so the last bone ends where it starts.
			const TArray<int32>& Points = BranchPoints[BranchIndex];
			const int32 TipPointIndex = Points.IsEmpty() ? INDEX_NONE : Points.Last();
			const float TipLFR = PointLengthFromRoot.IsValidIndex(TipPointIndex) ? PointLengthFromRoot[TipPointIndex] : 0.0f;
			for (int32 i = 0; i < Bones.Num(); ++i)
			{
				const float SegStart = PointLengthFromRoot[InBones[Bones[i]].PointIndex];
				const float SegEnd = (i + 1 < Bones.Num())
					? PointLengthFromRoot[InBones[Bones[i + 1]].PointIndex]
					: FMath::Max(TipLFR, SegStart);
				Anchors[i] = 0.5f * (SegStart + SegEnd);
			}
		}

		// Safety net for points on a branch that has no bones at all.
		const int32 FallbackBoneIndex = InBones.IsEmpty() ? INDEX_NONE : InBones[0].BoneIndex;

		// Build a normalized FBoneWeights from raw (bone, weight) pairs. Raw weights are scaled by
		// their max to dodge the [0,1] clamp in FBoneWeight; Settings re-normalizes to sum 1 and
		// keeps the strongest MaxBoneInfluences.
		auto MakeWeights = [&Settings](const TArray<TPair<FBoneIndexType, float>>& Raw) -> FBoneWeights
			{
				float MaxWeight = 0.0f;
				for (const TPair<FBoneIndexType, float>& Entry : Raw)
				{
					MaxWeight = FMath::Max(MaxWeight, Entry.Value);
				}
				if (MaxWeight <= 0.0f)
				{
					return {};
				}

				TArray<FBoneWeight, TInlineAllocator<8>> BoneWeights;
				for (const TPair<FBoneIndexType, float>& Entry : Raw)
				{
					if (Entry.Value > 0.0f)
					{
						BoneWeights.Add(FBoneWeight(Entry.Key, Entry.Value / MaxWeight));
					}
				}
				return FBoneWeights::Create(BoneWeights, Settings);
			};

		// Weights for one point on a branch, blended across that branch's own bones by length from
		// root. Keyed by branch so a fused junction point yields distinct weights per owning branch
		// rather than the single shared set that caused the cross-branch skinning artifacts.
		auto ComputeWeightsForBranchPoint = [&](const int32 BranchIndex, const float PointLFR) -> FBoneWeights
			{
				TArray<TPair<FBoneIndexType, float>> Influences;

				const bool bHasBranchBones = BonesPerBranch.IsValidIndex(BranchIndex) && !BonesPerBranch[BranchIndex].IsEmpty();
				if (!bHasBranchBones)
				{
					if (FallbackBoneIndex != INDEX_NONE)
					{
						Influences.Emplace(static_cast<FBoneIndexType>(FallbackBoneIndex), 1.0f);
					}
					return MakeWeights(Influences);
				}

				const TArray<int32>& Bones = BonesPerBranch[BranchIndex];
				const TArray<float>& Anchors = AnchorPerBranch[BranchIndex];

				// First anchor at or past the point's LFR; the bracket is [Upper - 1, Upper].
				int32 Upper = 0;
				while (Upper < Anchors.Num() && PointLFR > Anchors[Upper])
				{
					++Upper;
				}

				if (Upper == 0 || Upper == Anchors.Num())
				{
					// Before the first / after the last anchor (incl. cross-branch junction): clamp to nearest.
					const int32 NearestBone = Upper == 0 ? Bones[0] : Bones.Last();
					Influences.Emplace(static_cast<FBoneIndexType>(InBones[NearestBone].BoneIndex), 1.0f);
				}
				else
				{
					const int32 StartIndex = FMath::Max(0, Upper);
					const int32 EndIndex = FMath::Max(0, StartIndex - MaxBoneCount + 1);
					for (int32 i = StartIndex; i >= EndIndex; --i)
					{
						const int32 BoneIndex = Bones[i];

						const float StartAnchor = PointLengthFromRoot[InBones[BoneIndex].PointIndex];
						const float EndAnchor = Anchors[i];
						const float SegLen = FMath::Max((EndAnchor - StartAnchor) * 2.0f, UE_KINDA_SMALL_NUMBER);

						const float Dist = FMath::Max(FMath::Abs(PointLFR - Anchors[i]) / SegLen, UE_KINDA_SMALL_NUMBER);
						const float StiffenedWeight = FMath::Square(1.0f / FMath::Lerp(Dist, Dist * Dist, BlendStiffness));
						Influences.Emplace(static_cast<FBoneIndexType>(InBones[BoneIndex].BoneIndex), StiffenedWeight);
					}
				}

				return MakeWeights(Influences);
			};
		
		// Precompute weights per (branch, branch-local point). A fused junction point is processed
		// once per branch that contains it, each against that branch's own bones, so a vertex can
		// resolve to the weights of the branch it actually belongs to.
		TArray<TArray<FBoneWeights>> BranchPointBoneWeights;
		BranchPointBoneWeights.SetNum(NumBranches);
		for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
		{
			if (!BranchPoints.IsValidIndex(BranchIndex))
			{
				continue;
			}
			const TArray<int32>& Points = BranchPoints[BranchIndex];
			TArray<FBoneWeights>& BranchWeights = BranchPointBoneWeights[BranchIndex];
			BranchWeights.SetNum(Points.Num());
			for (int32 LocalPointIndex = 0; LocalPointIndex < Points.Num(); ++LocalPointIndex)
			{
				const int32 GlobalPointIndex = Points[LocalPointIndex];
				const float Lfr = PointLengthFromRoot.IsValidIndex(GlobalPointIndex) ? PointLengthFromRoot[GlobalPointIndex] : 0.0f;
				BranchWeights[LocalPointIndex] = ComputeWeightsForBranchPoint(BranchIndex, Lfr);
			}
		}

		// Resolve each vertex to the weights of its own branch's point. VertexBranchIds/PointIds come
		// straight from the mesh builder, so a vertex at a fused junction maps to the branch it was
		// built from rather than to a single shared point.
		TArray<FBoneWeights> VertexBoneAssignments;
		VertexBoneAssignments.Init({}, NumVertices);
		ParallelFor(
			NumVertices,
			[&](const int32 VertexIndex)
				{
					const int32 BranchIndex = VertexBranchIds[VertexIndex];
					const int32 LocalPointIndex = VertexBranchPointIds[VertexIndex];
					if (BranchPointBoneWeights.IsValidIndex(BranchIndex) && BranchPointBoneWeights[BranchIndex].IsValidIndex(LocalPointIndex))
					{
						VertexBoneAssignments[VertexIndex] = BranchPointBoneWeights[BranchIndex][LocalPointIndex];
					} 
					else
					{
						ensureMsgf(false, TEXT("No weight assigned to vertex index %d with point %d of branch %d"), VertexIndex, BranchIndex,
							LocalPointIndex);
					}
				}
		);

		return VertexBoneAssignments;
	}

	void AddCollisionToStaticMesh(const FManagedArrayCollection& Collection, const TObjectPtr<UStaticMesh> ExportMesh)
	{
		// TODO: Create 2 convex elements. One for trunk, one for canopy (child branches end points)
		UBodySetup* BodySetup = ExportMesh->GetBodySetup();
		if (!BodySetup)
		{
			BodySetup = NewObject<UBodySetup>(ExportMesh);
		}
		else
		{
			BodySetup->RemoveSimpleCollision();
		}

		const TManagedArray<FVector3f>& MeshVertices = Collection.GetAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);
		TArray<FVector> Vertices;
		Vertices.SetNum(MeshVertices.Num());
		for (int32 VertexID = 0; VertexID < MeshVertices.Num(); VertexID++)
		{
			Vertices[VertexID] = FVector(MeshVertices[VertexID]);
		}

		FKConvexElem ConvexElem;
		ConvexElem.VertexData = MoveTemp(Vertices);
		ConvexElem.UpdateElemBox();
		BodySetup->AggGeom.ConvexElems.Add(ConvexElem);

		BodySetup->bHasCookedCollisionData = true;
		BodySetup->InvalidatePhysicsData();
		BodySetup->CreatePhysicsMeshes();

		ExportMesh->SetBodySetup(BodySetup);
	}

	void SetupPhysicAsset(
		const FManagedArrayCollection& Collection,
		const EPVCollisionGeneration& CollisionGeneration,
		UPhysicsAsset* PhysicsAsset,
		TArray<Facades::FBoneNode> InBones
	)
	{
		if (!PhysicsAsset)
		{
			UE_LOGF(LogProceduralVegetation, Warning, "No physics asset specified to create physics bodies");
			return;
		}

		TArray<TObjectPtr<USkeletalBodySetup>> SkeletalBodySetups;

		TArray<Facades::FBoneNode> ReducedBones;
		Facades::FBoneFacade BoneFacade = Facades::FBoneFacade(Collection);
		Facades::FPointFacade PointFacade = Facades::FPointFacade(Collection);
		Facades::FPlantFacade PlantFacade = Facades::FPlantFacade(Collection);

		BoneFacade.CreateBoneData(ReducedBones, 1.0, false);

		for (const Facades::FBoneNode& Node : ReducedBones)
		{
			USkeletalBodySetup* BodySetup = NewObject<USkeletalBodySetup>(PhysicsAsset);

			auto MappedBone = InBones.FindByPredicate([Node](const Facades::FBoneNode& IterNode)
				{
					return Node.PointIndex == IterNode.PointIndex;
				});

			if (!MappedBone)
			{
				UE_LOGF(LogProceduralVegetation, Log, "MappedBone not found for BodySetup");
				continue;
			}

			if (!InBones.IsValidIndex(MappedBone->ParentBoneIndex))
			{
				UE_LOGF(LogProceduralVegetation, Log, "MapedBone not found for BodySetup");
				continue;
			}

			bool bTrunk = PlantFacade.IsTrunkIndex(Node.BranchIndex);

			if (bTrunk || CollisionGeneration == EPVCollisionGeneration::AllGenerations)
			{
				BodySetup->BoneName = MappedBone->BoneName;

				FKSphylElem Element;

				FVector BasePosition = Node.AbsolutePosition;
				float Radius = PointFacade.GetPointScale(Node.PointIndex);
				if (ReducedBones.IsValidIndex(Node.ParentBoneIndex))
				{
					BasePosition = ReducedBones[Node.ParentBoneIndex].AbsolutePosition;
					const int32 ParentPointIndex = ReducedBones[Node.ParentBoneIndex].PointIndex;
					if (ParentPointIndex != INDEX_NONE)
					{
						Radius = PointFacade.GetPointScale(ParentPointIndex);
					}
				}

				float Length = FVector::Dist(Node.AbsolutePosition, BasePosition);
				Element.Length = Length;
				Element.Radius = Radius * 1.25f;

				FVector Direction = (BasePosition - Node.AbsolutePosition);
				Direction.Normalize();

				FVector Axis = FVector::UpVector;
				FQuat Quat = FQuat::FindBetween(Axis, Direction);

				Element.Center = Direction * Length * 0.5;
				Element.Rotation = Quat.Rotator();

				if (Element.Length > 0)
				{
					BodySetup->AggGeom.SphylElems.Add(Element);
					BodySetup->CollisionTraceFlag = CTF_UseSimpleAsComplex;
					BodySetup->CreatePhysicsMeshes();
					SkeletalBodySetups.Add(BodySetup);
				}
			}
		}

		PhysicsAsset->SkeletalBodySetups = SkeletalBodySetups;
		PhysicsAsset->UpdateBodySetupIndexMap();
		PhysicsAsset->UpdateBoundsBodiesArray();
	}

	void BuildWindImportData(
		FDynamicWindSkeletalImportData& OutImportData,
		const FManagedArrayCollection& Collection,
		const TArray<PV::Facades::FBoneNode>& Bones
	)
	{
		const FBranchSimulationGroupIndexAttributeConstView SimulationGroupIndices = FBranchSimulationGroupIndexAttribute::GetAttribute(Collection);
		const PV::FPointEffectiveRadiusAttributeConstView EffectiveRadius = PV::FPointEffectiveRadiusAttribute::FindAttribute(Collection);
		const PV::FBranchRootEffectiveRadiusAttributeConstView BranchRootEffectiveRadius = PV::FBranchRootEffectiveRadiusAttribute::FindAttribute(Collection);
		const PV::FPointScaleAttributeConstView PointScale = PV::FPointScaleAttribute::GetAttribute(Collection);
		const PV::FPointLengthFromRootAttributeConstView LengthFromRoot = PV::FPointLengthFromRootAttribute::GetAttribute(Collection);
		const PV::Facades::FBranchFacade BranchFacade(Collection);
		const auto BranchPointsAttribute = PV::FBranchPointsAttribute::GetAttribute(Collection);
		const auto BranchParentNumberAttribute = PV::FBranchParentNumberAttribute::GetAttribute(Collection);
		bool bLoggedRadiusFallback = false;

		// A branch's ring 0 shares its point index with the parent ring it fuses to.
		auto ResolveBranchRootRadiusM = [&BranchRootEffectiveRadius, &PointScale, &BranchPointsAttribute, &BranchParentNumberAttribute]
			(const int32 BranchIndex) -> float
		{
			if (BranchRootEffectiveRadius.IsValidIndex(BranchIndex) && BranchRootEffectiveRadius[BranchIndex] > 0.0f)
			{
				return BranchRootEffectiveRadius[BranchIndex] * 0.01f;
			}

			return PV::AttributesHelper::GetBranchPointScale(
				PointScale, BranchPointsAttribute, BranchParentNumberAttribute, BranchIndex, 0) * 0.01f;
		};

		// EffectiveRadius is preferred where it carries a usable value, but the attribute can be present and still
		// hold zero for a given point. Selecting on IsValidIndex alone then exports that zero and discards the
		// authored PointScale sitting beside it, which is how a fully authored bone ends up with no section at all.
		// Select on the VALUE, so a zero effective radius falls through to the authored scale.
		auto ResolveAuthoredRadiusM = [&EffectiveRadius, &PointScale](const int32 PointIndex) -> float
		{
			const float EffectiveCm = EffectiveRadius.IsValidIndex(PointIndex) ? EffectiveRadius[PointIndex] : 0.0f;
			const float ScaleCm = PointScale.IsValidIndex(PointIndex) ? PointScale[PointIndex] : 0.0f;
			return (EffectiveCm > 0.0f ? EffectiveCm : ScaleCm) * 0.01f;
		};

		for (const PV::Facades::FBoneNode& Bone : Bones)
		{
			if (Bone.BranchIndex == INDEX_NONE)
			{
				continue;
			}

			const int32 SimulationGroupIndex = SimulationGroupIndices[Bone.BranchIndex];
			const int32 ParentBoneIndex = Bone.ParentBoneIndex;

			FDynamicWindJointImportData Joint;
			Joint.JointName = Bone.BoneName;
			Joint.SimulationGroupIndex = SimulationGroupIndex;

			int32 StartPointIndex = INDEX_NONE;
			int32 EndPointIndex = INDEX_NONE;
			bool bParentInSameBranch = false;

			if (Bone.PointIndex != INDEX_NONE && LengthFromRoot.IsValidIndex(Bone.PointIndex))
			{
				const PV::Facades::FBoneNode* ParentBone = Bones.IsValidIndex(ParentBoneIndex) ? &Bones[ParentBoneIndex] : nullptr;

				bParentInSameBranch = ParentBone != nullptr
					&& ParentBone->BranchIndex == Bone.BranchIndex
					&& ParentBone->PointIndex != INDEX_NONE
					&& LengthFromRoot.IsValidIndex(ParentBone->PointIndex);

				if (bParentInSameBranch)
				{
					StartPointIndex = ParentBone->PointIndex;
					EndPointIndex = Bone.PointIndex;
				}
				else
				{
					const TArray<int32>& BranchPoints = BranchFacade.GetPoints(Bone.BranchIndex);
					float NearestDelta = TNumericLimits<float>::Max();
					for (const int32 CandidatePointIndex : BranchPoints)
					{
						if (CandidatePointIndex == Bone.PointIndex || !LengthFromRoot.IsValidIndex(CandidatePointIndex))
						{
							continue;
						}

						const float Delta = LengthFromRoot[CandidatePointIndex] - LengthFromRoot[Bone.PointIndex];
						if (Delta > 0.0f && Delta < NearestDelta)
						{
							NearestDelta = Delta;
							EndPointIndex = CandidatePointIndex;
						}
					}

					if (EndPointIndex != INDEX_NONE)
					{
						StartPointIndex = Bone.PointIndex;
					}
				}
			}

			const bool bBranchRoot = StartPointIndex != INDEX_NONE
				&& !bParentInSameBranch
				&& Bones.IsValidIndex(ParentBoneIndex);

			// The segment's end radii seed the two-sample profile below when the branch carries no
			// intermediate rings, so they outlive the block that resolves them.
			float AuthoredRadiusStartM = 0.0f;
			float AuthoredRadiusEndM = 0.0f;

			if (StartPointIndex != INDEX_NONE && EndPointIndex != INDEX_NONE)
			{
				const float AuthoredSpanM = FMath::Max(LengthFromRoot[EndPointIndex] - LengthFromRoot[StartPointIndex], 0.0f);

				if (bBranchRoot)
				{
					const float BindSpanM = FVector::Distance(Bone.AbsolutePosition, Bones[ParentBoneIndex].AbsolutePosition) * 0.01f;
					Joint.AuthoredSegmentLengthM = (BindSpanM > UE_KINDA_SMALL_NUMBER) ? BindSpanM : AuthoredSpanM;
				}
				else
				{
					Joint.AuthoredSegmentLengthM = AuthoredSpanM;
				}

				AuthoredRadiusStartM = bBranchRoot
					? ResolveBranchRootRadiusM(Bone.BranchIndex)
					: ResolveAuthoredRadiusM(StartPointIndex);
				AuthoredRadiusEndM = ResolveAuthoredRadiusM(EndPointIndex);
			}

			if (Joint.AuthoredSegmentLengthM > 0.0f)
			{
				if (bBranchRoot)
				{
					Joint.AuthoredSampleDistancesM = { 0.0f, Joint.AuthoredSegmentLengthM };
					Joint.AuthoredRadiusSamplesM = { AuthoredRadiusStartM, AuthoredRadiusEndM };
				}

				const float StartDistanceM = bBranchRoot ? 0.0f : LengthFromRoot[StartPointIndex];
				const float EndDistanceM = StartDistanceM + Joint.AuthoredSegmentLengthM;
				const TArray<int32>& BranchPoints = BranchFacade.GetPoints(Bone.BranchIndex);

				for (const int32 PointIndex : BranchPoints)
				{
					if (bBranchRoot)
					{
						break;
					}

					if (LengthFromRoot.IsValidIndex(PointIndex)
						&& LengthFromRoot[PointIndex] >= StartDistanceM
						&& LengthFromRoot[PointIndex] <= EndDistanceM)
					{
						Joint.AuthoredSampleDistancesM.Add(LengthFromRoot[PointIndex] - StartDistanceM);
						Joint.AuthoredRadiusSamplesM.Add(ResolveAuthoredRadiusM(PointIndex));
					}
				}

				if (Joint.AuthoredRadiusSamplesM.Num() < 2)
				{
					Joint.AuthoredSampleDistancesM = { 0.0f, Joint.AuthoredSegmentLengthM };
					Joint.AuthoredRadiusSamplesM = { AuthoredRadiusStartM, AuthoredRadiusEndM };
				}
			}

			if (Joint.AuthoredSegmentLengthM <= 0.0f
				&& Bone.PointIndex != INDEX_NONE
				&& Bones.IsValidIndex(ParentBoneIndex))
			{
				const float OwnRadiusM = BranchFacade.IsTrunk(Bone.BranchIndex)
					? ResolveAuthoredRadiusM(Bone.PointIndex)
					: ResolveBranchRootRadiusM(Bone.BranchIndex);

				const TArray<int32>& BranchPoints = BranchFacade.GetPoints(Bone.BranchIndex);
				float NextPointSpanM = TNumericLimits<float>::Max();

				if (LengthFromRoot.IsValidIndex(Bone.PointIndex))
				{
					for (const int32 PointIndex : BranchPoints)
					{
						if (PointIndex != Bone.PointIndex && LengthFromRoot.IsValidIndex(PointIndex))
						{
							const float DeltaM = LengthFromRoot[PointIndex] - LengthFromRoot[Bone.PointIndex];
							if (DeltaM > 0.0f)
							{
								NextPointSpanM = FMath::Min(NextPointSpanM, DeltaM);
							}
						}
					}
				}

				const float BindSpanM = FVector::Distance(
					Bone.AbsolutePosition, Bones[ParentBoneIndex].AbsolutePosition) * 0.01f;
				const float SpanM = (NextPointSpanM < TNumericLimits<float>::Max())
					? NextPointSpanM
					: BindSpanM;

				if (OwnRadiusM > 0.0f && SpanM > UE_KINDA_SMALL_NUMBER)
				{
					Joint.AuthoredSegmentLengthM = SpanM;
					Joint.AuthoredSampleDistancesM = { 0.0f, SpanM };
					Joint.AuthoredRadiusSamplesM = { OwnRadiusM, OwnRadiusM };
				}
			}

			if (Joint.AuthoredSegmentLengthM <= 0.0f && !bLoggedRadiusFallback)
			{
				UE_LOGF(LogProceduralVegetation, Warning, "PVE DynamicWind export: authored structural radius/segment data unavailable for one or more bones; using fallback.");
				bLoggedRadiusFallback = true;
			}

			OutImportData.Joints.Add(MoveTemp(Joint));
		}
	}
}

namespace PV::Export
{
	void FExportProgressHandler::Initialize()
	{
		CurrentStage = EExportMeshStage::Max;
		CurrentProgress = 0.0f;
		TotalProgress = 0.0f;
		for (int32 Index = 0; Index < EnumToUnderlyingType(EExportMeshStage::Max); ++Index)
		{
			TotalProgress += GetStageWeight(StaticCast<EExportMeshStage>(Index));
		}
	}

	void FExportProgressHandler::UpdateStage(const EExportMeshStage InStage, const float InitialStageProgress)
	{
		CurrentStage = InStage;
		UpdateStageProgress(InitialStageProgress);
	}

	bool FExportProgressHandler::UpdateStageProgress(float InStageProgress)
	{
		InStageProgress = FMath::Clamp(InStageProgress, 0.0f, 1.0f);
		CurrentProgress = 0.0f;
		for (int32 Index = 0; Index < EnumToUnderlyingType(CurrentStage); ++Index)
		{
			CurrentProgress += GetStageWeight(StaticCast<EExportMeshStage>(Index));
		}
		CurrentProgress += GetStageWeight(CurrentStage) * InStageProgress;
		const float Progress = TotalProgress > 0 ? CurrentProgress / TotalProgress : 0.f;

		if (IsValidStage(CurrentStage))
		{
			return OnExportProgressUpdate.Execute(GetStageInfoText(CurrentStage), Progress);
		}
		return true;
	}

	float FExportProgressHandler::GetStageWeight(const EExportMeshStage InStage)
	{
		const bool bBuildNaniteAssemblies = EnumHasAnyFlags(ExportMeshStageMask, EExportMeshStageMask::BuildNaniteAssemblies);
		const bool bExportSkeletalMesh = EnumHasAnyFlags(ExportMeshStageMask, EExportMeshStageMask::ExportSkeletalMesh);
		const bool bAddCollision = EnumHasAnyFlags(ExportMeshStageMask, EExportMeshStageMask::AddCollision);

		switch (InStage)
		{
		case EExportMeshStage::InitializingExportMesh:
			return 1.f;
		case EExportMeshStage::AddingCollision:
			return bAddCollision ? 0.1f : 0.f;
		case EExportMeshStage::CombiningMeshes:
			return bBuildNaniteAssemblies ? 0.f : 1.f;
		case EExportMeshStage::CopyingMeshDataToOutputMesh:
			return 1.f;
		case EExportMeshStage::CreatingSkeleton:
			return bExportSkeletalMesh ? 2.f : 0.f;
		case EExportMeshStage::BuildingNaniteAssemblies:
			return bBuildNaniteAssemblies ? 3.f : 0.f;
		case EExportMeshStage::ImportingDynamicWind:
			return bExportSkeletalMesh ? 0.1f : 0.f;
		case EExportMeshStage::BuildingMesh:
			return bBuildNaniteAssemblies ? 3.f : 4.f;
		case EExportMeshStage::Complete:
			return 0.5f;
		default:
			break;
		}

		check(false);
		return 0.f;
	}

	FText FExportProgressHandler::GetStageInfoText(const EExportMeshStage InStage)
	{
		switch (InStage)
		{
		case EExportMeshStage::InitializingExportMesh:
			return LOCTEXT("ExportMeshStatus_InitializingExportMesh", "Initializing mesh data");
		case EExportMeshStage::AddingCollision:
			return LOCTEXT("ExportMeshStatus_AddingCollision", "Adding collision");
		case EExportMeshStage::CombiningMeshes:
			return LOCTEXT("ExportMeshStatus_CombiningMeshes", "Combining foliage meshes");
		case EExportMeshStage::CopyingMeshDataToOutputMesh:
			return LOCTEXT("ExportMeshStatus_CopyingMeshDataToOutputMesh", "Copying mesh data to output mesh");
		case EExportMeshStage::CreatingSkeleton:
			return LOCTEXT("ExportMeshStatus_ComputingBoneWeights", "Creating Skeleton");
		case EExportMeshStage::BuildingNaniteAssemblies:
			return LOCTEXT("ExportMeshStatus_BuildingNaniteAssemblies", "Building nanite assemblies");
		case EExportMeshStage::ImportingDynamicWind:
			return LOCTEXT("ExportMeshStatus_ImportingDynamicWind", "Importing dynamic wind");
		case EExportMeshStage::BuildingMesh:
			return LOCTEXT("ExportMeshStatus_BuildingMesh", "Building mesh");
		case EExportMeshStage::Complete:
			return LOCTEXT("ExportMeshStatus_Complete", "Complete");
		default:
			break;
		}

		check(false);
		return FText::FromString("Error");
	}

	bool FExportProgressHandler::IsValidStage(const EExportMeshStage InStage)
	{
		switch (InStage)
		{
		case EExportMeshStage::InitializingExportMesh:
			return true;
		case EExportMeshStage::AddingCollision:
			return EnumHasAnyFlags(ExportMeshStageMask, EExportMeshStageMask::AddCollision);
		case EExportMeshStage::CombiningMeshes:
			return !EnumHasAnyFlags(ExportMeshStageMask, EExportMeshStageMask::BuildNaniteAssemblies);
		case EExportMeshStage::CopyingMeshDataToOutputMesh:
			return true;
		case EExportMeshStage::CreatingSkeleton:
			return EnumHasAnyFlags(ExportMeshStageMask, EExportMeshStageMask::ExportSkeletalMesh);
		case EExportMeshStage::BuildingNaniteAssemblies:
			return EnumHasAnyFlags(ExportMeshStageMask, EExportMeshStageMask::BuildNaniteAssemblies);
		case EExportMeshStage::ImportingDynamicWind:
			return EnumHasAnyFlags(ExportMeshStageMask, EExportMeshStageMask::ExportSkeletalMesh);
		case EExportMeshStage::BuildingMesh:
			return true;
		case EExportMeshStage::Complete:
			return true;
		default:
			break;
		}

		return false;
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITOR
