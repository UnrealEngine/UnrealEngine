// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "Exporter/PVExportHelper.h"

#include <atomic>

#include "DynamicWindImportData.h"
#include "MaterialDomain.h"
#include "ProceduralVegetationModule.h"
#include "SkeletalMeshAttributes.h"
#include "StaticMeshResources.h"
#include "UDynamicMesh.h"

#include "Animation/Skeleton.h"

#include "AssetRegistry/AssetData.h"

#include "AssetUtils/MeshDescriptionUtil.h"

#include "Async/ParallelFor.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicVertexSkinWeightsAttribute.h"

#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"

#include "Facades/PVBoneFacade.h"
#include "Facades/PVBranchFacade.h"
#include "Facades/PVPlantFacade.h"
#include "Facades/PVPointFacade.h"

#include "Helpers/PVAttributesHelper.h"
#include "Helpers/PVMeshBuffer.h"
#include "Helpers/PVPlantTraversalHelper.h"
#include "Helpers/PVUtilities.h"

#include "Materials/Material.h"

#include "Misc/Paths.h"

#include "Params/PVExportParams.h"

#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "Utils/PVAttributes.h"

#define LOCTEXT_NAMESPACE "PVExportHelper"

namespace PV::Export::Internal
{
	int32 GetMaxMaterialID(const UE::Geometry::FDynamicMesh3& InMesh)
	{
		if (!InMesh.HasAttributes() || !InMesh.Attributes()->HasMaterialID())
		{
			return INDEX_NONE;
		}

		const UE::Geometry::FDynamicMeshMaterialAttribute& MaterialIDs = *InMesh.Attributes()->GetMaterialID();

		int32 MaxMaterialID = INDEX_NONE;
		for (const int32 TriangleID : InMesh.TriangleIndicesItr())
		{
			MaxMaterialID = FMath::Max(MaxMaterialID, MaterialIDs.GetValue(TriangleID));
		}
		return MaxMaterialID;
	}

	TArray<FSoftObjectPath> ResolveMaterialSlots(const TConstArrayView<FSoftObjectPath> InMaterialPaths, const int32 InMaxMaterialID)
	{
		TObjectPtr<UMaterialInterface> DefaultMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
		if (!DefaultMaterial)
		{
			DefaultMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial"));
		}
		check(DefaultMaterial);

		const FSoftObjectPath DefaultMaterialPath(DefaultMaterial);

		const int32 MinNumSlots = FMath::Max(InMaxMaterialID + 1, 1);

		TArray<FSoftObjectPath> Slots;
		Slots.Reserve(FMath::Max(InMaterialPaths.Num(), MinNumSlots));
		for (const FSoftObjectPath& MaterialPath : InMaterialPaths)
		{
			const TObjectPtr<UMaterialInterface> Material = MaterialPath.IsNull()
				? nullptr
				: LoadObject<UMaterialInterface>(nullptr, *MaterialPath.ToString(), nullptr, LOAD_NoWarn | LOAD_Quiet);
			Slots.Add(Material ? MaterialPath : DefaultMaterialPath);
		}

		for (int32 SlotIndex = Slots.Num(); SlotIndex < MinNumSlots; ++SlotIndex)
		{
			Slots.Add(DefaultMaterialPath);
		}
		return Slots;
	}

	void GetMeshMaterials(const TObjectPtr<UObject> InMeshObject, TArray<FSoftObjectPath>& OutMaterials)
	{
		if (const TObjectPtr<UStaticMesh> StaticMesh = Cast<UStaticMesh>(InMeshObject))
		{
			OutMaterials.Reserve(OutMaterials.Num() + StaticMesh->GetStaticMaterials().Num());
			for (const FStaticMaterial& StaticMaterial : StaticMesh->GetStaticMaterials())
			{
				OutMaterials.Add(StaticMaterial.MaterialInterface);
			}
		}
		else if (const TObjectPtr<USkeletalMesh> SkeletalMesh = Cast<USkeletalMesh>(InMeshObject))
		{
			OutMaterials.Reserve(OutMaterials.Num() + SkeletalMesh->GetMaterials().Num());
			for (const FSkeletalMaterial& SkeletalMaterial : SkeletalMesh->GetMaterials())
			{
				OutMaterials.Add(SkeletalMaterial.MaterialInterface);
			}
		}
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
				GetMeshMaterials(MeshObject, Materials);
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
				GetMeshMaterials(MeshObject, Materials);
			}
		}

		UE::MeshDescription::InitializeAutoGeneratedAttributes(*MeshDescription, &TempBuildSettings);

		return MeshDescription;
	}

	bool GetFoliageInstances(
		const FManagedArrayCollection& InRefinedSkeleton,
		const FManagedArrayCollection& InOriginalSkeleton,
		TArray<FSoftObjectPath>& OutFoliagePaths,
		TArray<TArray<FTransform>>& OutInstanceTransforms,
		const TArray<Facades::FBoneNode>* const InBones,
		TArray<TArray<int32>>* OutInstancesParentBones,
		TArray<TArray<int32>>* OutInstanceIDs
	)
	{
		const Facades::FFoliageFacade FoliageFacade(InRefinedSkeleton);
		const FFoliageMeshPathAttributeConstView FoliageMeshPaths = FFoliageMeshPathAttribute::FindAttribute(InRefinedSkeleton);
		const FFoliageNameIDAttributeConstView FoliageNameID = FFoliageNameIDAttribute::FindAttribute(InRefinedSkeleton);

		if (!FoliageMeshPaths.IsValid() || !FoliageNameID.IsValid())
		{
			return false;
		}

		const FFoliageBranchIDAttributeConstView FoliageBranchID = FFoliageBranchIDAttribute::FindAttribute(InRefinedSkeleton);
		const FFoliageLengthFromRootAttributeConstView FoliageLengthFromRoot = FFoliageLengthFromRootAttribute::FindAttribute(InRefinedSkeleton);

		const bool bCanResolveParentBones = FoliageBranchID.IsValid() && FoliageLengthFromRoot.IsValid();
		UE_CLOGF(!bCanResolveParentBones && InBones != nullptr, LogProceduralVegetation, Warning,
			"Foliage carries no branch id or length from root, so its instances cannot be parented to a bone.");

		const FPointLengthFromRootAttributeConstView PointLengthFromRoot = FPointLengthFromRootAttribute::FindAttribute(InOriginalSkeleton);

		const FFoliageInstanceIDAttributeConstView FoliageInstanceIDs = FFoliageInstanceIDAttribute::FindAttribute(InRefinedSkeleton);

		if (InBones != nullptr && OutInstancesParentBones != nullptr
			&& (!FoliageBranchID.IsValid() || !FoliageLengthFromRoot.IsValid() || !PointLengthFromRoot.IsValid()))
		{
			return false;
		}

		OutFoliagePaths.Reserve(FoliageMeshPaths.Num());
		OutInstanceTransforms.Reserve(FoliageMeshPaths.Num());

		if (OutInstancesParentBones)
		{
			OutInstancesParentBones->Reserve(FoliageMeshPaths.Num());
		}
		if (OutInstanceIDs)
		{
			OutInstanceIDs->Reserve(FoliageMeshPaths.Num());
		}

		// Instances that resolve no bone still need an entry, so that the parent bones stay parallel with
		// the transforms; callers index the two in lockstep.
		const int32 FallbackParentBone = (InBones && !InBones->IsEmpty()) ? (*InBones)[0].BoneIndex : INDEX_NONE;

		const bool bHasPointAnchors = PointLengthFromRoot.IsValid();
		UE_CLOGF(!bHasPointAnchors && InBones != nullptr, LogProceduralVegetation, Warning,
			"The original skeleton carries no point length from root, so foliage instances will be parented to their nearest bone.");

		for (int32 FoliageIndex = 0; FoliageIndex < FoliageMeshPaths.Num(); ++FoliageIndex)
		{
			TObjectPtr<UObject> MeshObject = LoadObject<UObject>(nullptr, *FoliageMeshPaths[FoliageIndex], {}, LOAD_NoWarn | LOAD_Quiet);
			if (MeshObject == nullptr || !(MeshObject->IsA<UStaticMesh>() || MeshObject->IsA<USkeletalMesh>()))
			{
				continue;
			}

			OutFoliagePaths.Add(MeshObject);
			TArray<FTransform> InstanceTransforms;
			TArray<int32> ParentBones;
			TArray<int32> InstanceIDs;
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

				if (OutInstanceIDs)
				{
					InstanceIDs.Add(FoliageInstanceIDs.IsValid() ? FoliageInstanceIDs[FoliageInstanceIndex] : INDEX_NONE);
				}

				if (InBones && OutInstancesParentBones && bCanResolveParentBones)
				{
					const int32 BranchIndex = FoliageBranchID[FoliageInstanceIndex];
					const float FoliageLFR = FoliageLengthFromRoot[FoliageInstanceIndex];
					bool bBoneIDAssigned = false;

					bool bGreaterThanLastPoint = false;
					int32 LastBoneIndex = INDEX_NONE;

					for (int32 BoneIndex = 0; bHasPointAnchors && BoneIndex < InBones->Num(); ++BoneIndex)
					{
						const Facades::FBoneNode& Bone = (*InBones)[BoneIndex];
						if (Bone.BranchIndex != BranchIndex || !PointLengthFromRoot.IsValidIndex(Bone.PointIndex))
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
			if (OutInstanceIDs)
			{
				OutInstanceIDs->Add(MoveTemp(InstanceIDs));
			}
		}

		return true;
	}

	void AppendFoliagePaletteMaterials(const FManagedArrayCollection& InRefinedSkeleton, TArray<FSoftObjectPath>& OutMaterialSlots)
	{
		const FFoliageMeshPathAttributeConstView FoliageMeshPaths = FFoliageMeshPathAttribute::FindAttribute(InRefinedSkeleton);

		if (!FoliageMeshPaths.IsValid())
		{
			return;
		}

		TArray<FSoftObjectPath> MeshMaterials;
		for (int32 FoliageIndex = 0; FoliageIndex < FoliageMeshPaths.Num(); ++FoliageIndex)
		{
			const TObjectPtr<UObject> MeshObject = LoadObject<UObject>(nullptr, *FoliageMeshPaths[FoliageIndex], {}, LOAD_NoWarn | LOAD_Quiet);

			MeshMaterials.Reset();
			GetMeshMaterials(MeshObject, MeshMaterials);
			for (const FSoftObjectPath& MaterialPath : MeshMaterials)
			{
				if (!MaterialPath.IsNull())
				{
					OutMaterialSlots.AddUnique(MaterialPath);
				}
			}
		}
	}

	EMeshSkinWeightsResult ApplyMeshSkinWeights(
		const UE::Geometry::FDynamicMesh3& InMesh,
		const int32 InVertexOffset,
		const int32 InNumBones,
		PV::Export::FPVMeshBuffer& InOutBuffer,
		int32& OutNumUnskinnedVertices
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::Export::Internal::ApplyMeshSkinWeights);

		OutNumUnskinnedVertices = 0;

		check(InOutBuffer.NumVertices() >= InVertexOffset + InMesh.VertexCount());

		const UE::Geometry::FDynamicMeshVertexSkinWeightsAttribute* const SkinWeights = InMesh.HasAttributes()
			? InMesh.Attributes()->GetSkinWeightsAttribute(FSkeletalMeshAttributes::DefaultSkinWeightProfileName)
			: nullptr;
		if (SkinWeights == nullptr)
		{
			return EMeshSkinWeightsResult::Missing;
		}

		std::atomic<int32> NumUnskinnedVertices = 0;
		const auto SetVertexWeights = [SkinWeights, InNumBones, &InOutBuffer, &NumUnskinnedVertices]
			(const int32 InVertexID, const int32 InBufferIndex)
			{
				UE::AnimationCore::FBoneWeights Weights;
				SkinWeights->GetValue(InVertexID, Weights);

				if (Weights.Num() == 0)
				{
					NumUnskinnedVertices.fetch_add(1, std::memory_order_relaxed);
					return;
				}

				for (int32 WeightIndex = 0; WeightIndex < Weights.Num(); ++WeightIndex)
				{
					if (Weights[WeightIndex].GetBoneIndex() >= InNumBones)
					{
						NumUnskinnedVertices.fetch_add(1, std::memory_order_relaxed);
						return;
					}
				}
				InOutBuffer.SetVertexBoneWeights(InBufferIndex, Weights.ToArrayView());
			};

		if (InMesh.IsCompactV())
		{
			ParallelFor(
				InMesh.VertexCount(),
				[&SetVertexWeights, InVertexOffset](const int32 VertexID)
					{
						SetVertexWeights(VertexID, InVertexOffset + VertexID);
					}
			);
		}
		else
		{
			TArray<int32> VertexIDs;
			VertexIDs.Reserve(InMesh.VertexCount());
			for (const int32 VertexID : InMesh.VertexIndicesItr())
			{
				VertexIDs.Add(VertexID);
			}

			ParallelFor(
				VertexIDs.Num(),
				[&SetVertexWeights, &VertexIDs, InVertexOffset](const int32 Index)
					{
						SetVertexWeights(VertexIDs[Index], InVertexOffset + Index);
					}
			);
		}

		OutNumUnskinnedVertices = NumUnskinnedVertices.load(std::memory_order_relaxed);

		return OutNumUnskinnedVertices > 0 ? EMeshSkinWeightsResult::PartiallyApplied : EMeshSkinWeightsResult::Applied;
	}

	void AddCollisionToStaticMesh(const UE::Geometry::FDynamicMesh3& InMesh, const TObjectPtr<UStaticMesh> ExportMesh)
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

		TArray<FVector> Vertices;
		Vertices.Reserve(InMesh.VertexCount());
		for (const int32 VertexID : InMesh.VertexIndicesItr())
		{
			Vertices.Add(InMesh.GetVertex(VertexID));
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
		TConstArrayView<Facades::FBoneNode> InBones
	)
	{
		if (!PhysicsAsset)
		{
			UE_LOGF(LogProceduralVegetation, Warning, "No physics asset specified to create physics bodies");
			return;
		}

		TArray<TObjectPtr<USkeletalBodySetup>> SkeletalBodySetups;

		TArray<Facades::FBoneNode> ReducedBones;
		const Facades::FBoneFacade BoneFacade = Facades::FBoneFacade(Collection);
		const Facades::FPointFacade PointFacade = Facades::FPointFacade(Collection);
		const Facades::FPlantFacade PlantFacade = Facades::FPlantFacade(Collection);

		BoneFacade.CreateBoneData(ReducedBones, /*InReductionStrength=*/1.0f, /*InMaxBoneArcLength=*/0.0f);

		TArray<int32> BoneIndexByPoint;
		BoneIndexByPoint.Init(INDEX_NONE, PointFacade.GetElementCount());
		for (int32 BoneIndex = 0; BoneIndex < InBones.Num(); ++BoneIndex)
		{
			if (BoneIndexByPoint.IsValidIndex(InBones[BoneIndex].PointIndex))
			{
				BoneIndexByPoint[InBones[BoneIndex].PointIndex] = BoneIndex;
			}
		}

		for (const Facades::FBoneNode& Node : ReducedBones)
		{
			USkeletalBodySetup* BodySetup = NewObject<USkeletalBodySetup>(PhysicsAsset);

			const int32 MappedBoneIndex = BoneIndexByPoint.IsValidIndex(Node.PointIndex)
				? BoneIndexByPoint[Node.PointIndex]
				: INDEX_NONE;
			if (!InBones.IsValidIndex(MappedBoneIndex))
			{
				UE_LOGF(LogProceduralVegetation, Log, "MappedBone not found for BodySetup");
				continue;
			}

			const Facades::FBoneNode& MappedBone = InBones[MappedBoneIndex];
			if (!InBones.IsValidIndex(MappedBone.ParentBoneIndex))
			{
				UE_LOGF(LogProceduralVegetation, Log, "MappedBone parent not found for BodySetup");
				continue;
			}

			const bool bTrunk = PlantFacade.IsTrunkIndex(Node.BranchIndex);

			if (bTrunk || CollisionGeneration == EPVCollisionGeneration::AllGenerations)
			{
				BodySetup->BoneName = MappedBone.BoneName;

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

				const float Length = FVector::Dist(Node.AbsolutePosition, BasePosition);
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

	TArray<int32> ComputeBranchSimulationGroups(const FManagedArrayCollection& InSkeleton)
	{
		using namespace PV::PlantTraversalHelper;

		const FPointScaleAttributeConstView PointScales = FPointScaleAttribute::FindAttribute(InSkeleton);
		const FBranchPointsAttributeConstView BranchPoints = FBranchPointsAttribute::FindAttribute(InSkeleton);
		const FBranchParentNumberAttributeConstView BranchParentNumbers = FBranchParentNumberAttribute::FindAttribute(InSkeleton);
		const FBranchNumberAttributeConstView BranchNumbers = FBranchNumberAttribute::FindAttribute(InSkeleton);

		TArray<int32> SimulationGroups;
		if (!ValidateAttributeCollection(PointScales, BranchPoints, BranchParentNumbers, BranchNumbers))
		{
			UE_LOGF(LogProceduralVegetation, Warning,
				"The skeleton carries no branch topology to group for wind, so the exported mesh gets no wind joints.");
			return SimulationGroups;
		}

		const int32 NumBranches = BranchPoints.Num();

		TArray<float> BranchRootScales;
		BranchRootScales.Reserve(NumBranches);

		TBitArray<> PointlessBranches(false, NumBranches);

		float MinScale = TNumericLimits<float>::Max();
		float MaxScale = TNumericLimits<float>::Min();

		int32 NumPointlessBranches = 0;
		for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
		{
			if (BranchPoints[BranchIndex].IsEmpty())
			{
				++NumPointlessBranches;
				PointlessBranches[BranchIndex] = true;
				BranchRootScales.Add(0.0f);
				continue;
			}

			const float RootScale =
				AttributesHelper::GetBranchPointScale(PointScales, BranchPoints, BranchParentNumbers, BranchIndex, 0);
			BranchRootScales.Add(RootScale);

			MinScale = FMath::Min(MinScale, RootScale);
			MaxScale = FMath::Max(MaxScale, RootScale);
		}

		UE_CLOGF(NumPointlessBranches > 0, LogProceduralVegetation, Warning,
			"%i of %i branches carry no points, so they take the thinnest wind simulation group.",
			NumPointlessBranches, NumBranches);

		const UE::Math::TVector2<float> InputRange(MinScale, MaxScale);
		const UE::Math::TVector2<float> OutputRange(1.0f, 0.0f);
		for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
		{
			BranchRootScales[BranchIndex] = PointlessBranches[BranchIndex]
				? OutputRange.X
				: FMath::GetMappedRangeValueClamped(InputRange, OutputRange, BranchRootScales[BranchIndex]);
		}

		const FBranchNumberToIndexTable BranchNumberToIndex(BranchNumbers);
		for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
		{
			if (PointlessBranches[BranchIndex])
			{
				continue;
			}

			const int32 ParentIndex = GetBranchParentIndex(BranchParentNumbers, BranchNumberToIndex, BranchIndex);
			if (BranchRootScales.IsValidIndex(ParentIndex) && ParentIndex > 0 && !PointlessBranches[ParentIndex])
			{
				BranchRootScales[ParentIndex] = FMath::Min(BranchRootScales[BranchIndex], BranchRootScales[ParentIndex]);
			}
		}

		SimulationGroups.Reserve(NumBranches);
		for (const float RootScale : BranchRootScales)
		{
			SimulationGroups.Add(FMath::RoundToInt32(RootScale * 2.0f));
		}

		return SimulationGroups;
	}

	void BuildWindImportData(
		FDynamicWindSkeletalImportData& OutImportData,
		const TConstArrayView<int32> InBranchSimulationGroups,
		const FManagedArrayCollection& Collection,
		const TConstArrayView<PV::Facades::FBoneNode> InBones
	)
	{
		OutImportData.Joints.Reset(InBones.Num());

		const PV::FPointEffectiveRadiusAttributeConstView EffectiveRadius = PV::FPointEffectiveRadiusAttribute::FindAttribute(Collection);
		const PV::FBranchRootEffectiveRadiusAttributeConstView BranchRootEffectiveRadius = PV::FBranchRootEffectiveRadiusAttribute::FindAttribute(Collection);
		const PV::FPointScaleAttributeConstView PointScale = PV::FPointScaleAttribute::GetAttribute(Collection);
		const PV::FPointLengthFromRootAttributeConstView LengthFromRoot = PV::FPointLengthFromRootAttribute::GetAttribute(Collection);
		const PV::Facades::FBranchFacade BranchFacade(Collection);
		const auto BranchPointsAttribute = PV::FBranchPointsAttribute::GetAttribute(Collection);
		const auto BranchParentNumberAttribute = PV::FBranchParentNumberAttribute::GetAttribute(Collection);
		bool bLoggedRadiusFallback = false;

		auto ResolveBranchRootRadiusM = [&BranchRootEffectiveRadius, &PointScale, &BranchPointsAttribute, &BranchParentNumberAttribute](const int32 BranchIndex)
		{
			if (BranchRootEffectiveRadius.IsValidIndex(BranchIndex) && BranchRootEffectiveRadius[BranchIndex] > 0.0f)
			{
				return BranchRootEffectiveRadius[BranchIndex] * 0.01f;
			}
			return PV::AttributesHelper::GetBranchPointScale(
				PointScale, BranchPointsAttribute, BranchParentNumberAttribute, BranchIndex, 0) * 0.01f;
		};

		auto ResolveAuthoredRadiusM = [&EffectiveRadius, &PointScale](const int32 PointIndex)
		{
			const float EffectiveCm = EffectiveRadius.IsValidIndex(PointIndex) ? EffectiveRadius[PointIndex] : 0.0f;
			const float ScaleCm = PointScale.IsValidIndex(PointIndex) ? PointScale[PointIndex] : 0.0f;
			return (EffectiveCm > 0.0f ? EffectiveCm : ScaleCm) * 0.01f;
		};

		for (int32 BoneIndex = 0; BoneIndex < InBones.Num(); ++BoneIndex)
		{
			const PV::Facades::FBoneNode& Bone = InBones[BoneIndex];
			if (!InBranchSimulationGroups.IsValidIndex(Bone.BranchIndex))
			{
				continue;
			}

			FDynamicWindJointImportData Joint;
			Joint.JointName = Bone.BoneName;
			Joint.SimulationGroupIndex = InBranchSimulationGroups[Bone.BranchIndex];

			const int32 ParentBoneIndex = Bone.ParentBoneIndex;
			const PV::Facades::FBoneNode* ParentBone = InBones.IsValidIndex(ParentBoneIndex) ? &InBones[ParentBoneIndex] : nullptr;
			const bool bParentInSameBranch = ParentBone != nullptr
				&& ParentBone->BranchIndex == Bone.BranchIndex
				&& ParentBone->PointIndex != INDEX_NONE
				&& LengthFromRoot.IsValidIndex(ParentBone->PointIndex);
			int32 StartPointIndex = bParentInSameBranch ? ParentBone->PointIndex : Bone.PointIndex;
			int32 EndPointIndex = bParentInSameBranch ? Bone.PointIndex : INDEX_NONE;

			if (!bParentInSameBranch && Bone.PointIndex != INDEX_NONE && LengthFromRoot.IsValidIndex(Bone.PointIndex))
			{
				float NearestDelta = TNumericLimits<float>::Max();
				for (const int32 CandidatePointIndex : BranchFacade.GetPoints(Bone.BranchIndex))
				{
					if (CandidatePointIndex != Bone.PointIndex && LengthFromRoot.IsValidIndex(CandidatePointIndex))
					{
						const float Delta = LengthFromRoot[CandidatePointIndex] - LengthFromRoot[Bone.PointIndex];
						if (Delta > 0.0f && Delta < NearestDelta)
						{
							NearestDelta = Delta;
							EndPointIndex = CandidatePointIndex;
						}
					}
				}
			}

			const bool bBranchRoot = StartPointIndex != INDEX_NONE && !bParentInSameBranch && ParentBone != nullptr;
			float StartRadiusM = 0.0f;
			float EndRadiusM = 0.0f;
			if (StartPointIndex != INDEX_NONE && EndPointIndex != INDEX_NONE)
			{
				const float AuthoredSpanM = FMath::Max(LengthFromRoot[EndPointIndex] - LengthFromRoot[StartPointIndex], 0.0f);
				const float BindSpanM = bBranchRoot ? FVector::Distance(Bone.AbsolutePosition, ParentBone->AbsolutePosition) * 0.01f : 0.0f;
				Joint.AuthoredSegmentLengthM = bBranchRoot && BindSpanM > UE_KINDA_SMALL_NUMBER ? BindSpanM : AuthoredSpanM;
				StartRadiusM = bBranchRoot ? ResolveBranchRootRadiusM(Bone.BranchIndex) : ResolveAuthoredRadiusM(StartPointIndex);
				EndRadiusM = ResolveAuthoredRadiusM(EndPointIndex);
			}

			if (Joint.AuthoredSegmentLengthM > 0.0f)
			{
				const float StartDistanceM = bBranchRoot ? 0.0f : LengthFromRoot[StartPointIndex];
				const float EndDistanceM = StartDistanceM + Joint.AuthoredSegmentLengthM;
				if (!bBranchRoot)
				{
					for (const int32 PointIndex : BranchFacade.GetPoints(Bone.BranchIndex))
					{
						if (LengthFromRoot.IsValidIndex(PointIndex)
							&& LengthFromRoot[PointIndex] >= StartDistanceM
							&& LengthFromRoot[PointIndex] <= EndDistanceM)
						{
							Joint.AuthoredSampleDistancesM.Add(LengthFromRoot[PointIndex] - StartDistanceM);
							Joint.AuthoredRadiusSamplesM.Add(ResolveAuthoredRadiusM(PointIndex));
						}
					}
				}
				if (Joint.AuthoredRadiusSamplesM.Num() < 2)
				{
					Joint.AuthoredSampleDistancesM = { 0.0f, Joint.AuthoredSegmentLengthM };
					Joint.AuthoredRadiusSamplesM = { StartRadiusM, EndRadiusM };
				}
			}

			if (Joint.AuthoredSegmentLengthM <= 0.0f && Bone.PointIndex != INDEX_NONE && ParentBone != nullptr)
			{
				const float RadiusM = BranchFacade.IsTrunk(Bone.BranchIndex)
					? ResolveAuthoredRadiusM(Bone.PointIndex)
					: ResolveBranchRootRadiusM(Bone.BranchIndex);
				const float BindSpanM = FVector::Distance(Bone.AbsolutePosition, ParentBone->AbsolutePosition) * 0.01f;
				if (RadiusM > 0.0f && BindSpanM > UE_KINDA_SMALL_NUMBER)
				{
					Joint.AuthoredSegmentLengthM = BindSpanM;
					Joint.AuthoredSampleDistancesM = { 0.0f, BindSpanM };
					Joint.AuthoredRadiusSamplesM = { RadiusM, RadiusM };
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

	FFoliageBoneTable BuildFoliageBoneTable(
		const int32 InNumPlantBones,
		const TArray<TArray<FTransform>>& InInstanceTransforms,
		const TArray<TArray<int32>>& InParentBones,
		const TArray<TArray<int32>>& InInstanceIDs
	)
	{
		check(InInstanceTransforms.Num() == InParentBones.Num());

		int32 NumInstances = 0;
		for (const TArray<int32>& EntryParents : InParentBones)
		{
			NumInstances += EntryParents.Num();
		}

		FFoliageBoneTable Table;
		Table.ParentBones.Reserve(NumInstances);
		Table.Transforms.Reserve(NumInstances);
		Table.BoneByInstanceID.Reserve(NumInstances);

		bool bAllIdentified = NumInstances > 0;
		for (int32 EntryIndex = 0; EntryIndex < InParentBones.Num(); ++EntryIndex)
		{
			const TArray<int32>& EntryParents = InParentBones[EntryIndex];
			const TArray<FTransform>& EntryTransforms = InInstanceTransforms[EntryIndex];
			check(EntryTransforms.Num() == EntryParents.Num());

			for (int32 InstanceIndex = 0; InstanceIndex < EntryParents.Num(); ++InstanceIndex)
			{
				const int32 BoneIndex = InNumPlantBones + Table.ParentBones.Num();
				Table.ParentBones.Add(EntryParents[InstanceIndex]);

				Table.Transforms.Add(EntryTransforms[InstanceIndex]);

				const int32 InstanceID = InInstanceIDs.IsValidIndex(EntryIndex)
					&& InInstanceIDs[EntryIndex].IsValidIndex(InstanceIndex)
					? InInstanceIDs[EntryIndex][InstanceIndex]
					: INDEX_NONE;

				if (InstanceID == INDEX_NONE || Table.BoneByInstanceID.Contains(InstanceID))
				{
					bAllIdentified = false;
					continue;
				}
				Table.BoneByInstanceID.Add(InstanceID, BoneIndex);
			}
		}

		Table.bAllIdentified = bAllIdentified;
		return Table;
	}

	TArray<FTransform> BuildPlantBoneWorldTransforms(const TConstArrayView<Facades::FBoneNode> InBoneNodes)
	{
		TArray<FTransform> PlantBoneWorldTransforms;
		PlantBoneWorldTransforms.SetNum(InBoneNodes.Num());

		for (const Facades::FBoneNode& BoneNode : InBoneNodes)
		{
			FTransform BoneTransform = BoneNode.BoneTransform;
			if (BoneNode.ParentBoneIndex != INDEX_NONE)
			{
				BoneTransform = BoneTransform * FTransform(InBoneNodes[BoneNode.ParentBoneIndex].AbsolutePosition);
			}
			PlantBoneWorldTransforms[BoneNode.BoneIndex] = BoneTransform;
		}

		return PlantBoneWorldTransforms;
	}

	void SeedChainBones(
		const TConstArrayView<Facades::FBoneNode> InBoneNodes,
		const TConstArrayView<FTransform> InPlantBoneTransforms,
		const FFoliageBoneTable& InFoliageBones,
		FPVMeshBuffer& OutBuffer
	)
	{
		check(InPlantBoneTransforms.Num() == InBoneNodes.Num());

		const int32 NumPlantBones = InBoneNodes.Num();
		OutBuffer.SetNumBones(NumPlantBones + InFoliageBones.Num());

		for (const Facades::FBoneNode& BoneNode : InBoneNodes)
		{
			OutBuffer.SetBoneName(BoneNode.BoneIndex, BoneNode.BoneName.ToString());
			OutBuffer.SetBoneParent(BoneNode.BoneIndex, BoneNode.ParentBoneIndex);
			OutBuffer.SetBoneTransform(BoneNode.BoneIndex, InPlantBoneTransforms[BoneNode.BoneIndex]);
		}

		for (int32 FoliageBoneIndex = 0; FoliageBoneIndex < InFoliageBones.Num(); ++FoliageBoneIndex)
		{
			const int32 BoneIndex = NumPlantBones + FoliageBoneIndex;
			OutBuffer.SetBoneName(BoneIndex, FString::Printf(TEXT("Foliage_%d"), BoneIndex));
			OutBuffer.SetBoneParent(BoneIndex, InFoliageBones.ParentBones[FoliageBoneIndex]);
			OutBuffer.SetBoneTransform(BoneIndex, InFoliageBones.Transforms[FoliageBoneIndex]);
		}
	}

	int32 ResolveFoliageInstanceBones(
		const FFoliageBoneTable& InTable,
		const int32 InNumPlantBones,
		TArray<TArray<FTransform>>& InOutInstanceTransforms,
		const TArray<TArray<int32>>& InInstanceIDs,
		TArray<TArray<int32>>& OutInstanceBones
	)
	{
		OutInstanceBones.Reset();
		OutInstanceBones.SetNum(InOutInstanceTransforms.Num());

		int32 NumInstances = 0;
		for (const TArray<FTransform>& EntryTransforms : InOutInstanceTransforms)
		{
			NumInstances += EntryTransforms.Num();
		}

		const bool bCanBindByOrdinal = !InTable.bAllIdentified && NumInstances == InTable.Num();

		int32 NumDropped = 0;
		int32 FlatOrdinal = 0;
		for (int32 EntryIndex = 0; EntryIndex < InOutInstanceTransforms.Num(); ++EntryIndex)
		{
			TArray<FTransform>& EntryTransforms = InOutInstanceTransforms[EntryIndex];
			TArray<int32>& EntryBones = OutInstanceBones[EntryIndex];
			EntryBones.Reserve(EntryTransforms.Num());

			int32 NumKept = 0;
			for (int32 InstanceIndex = 0; InstanceIndex < EntryTransforms.Num(); ++InstanceIndex, ++FlatOrdinal)
			{
				const int32 InstanceID = InInstanceIDs.IsValidIndex(EntryIndex)
					&& InInstanceIDs[EntryIndex].IsValidIndex(InstanceIndex)
					? InInstanceIDs[EntryIndex][InstanceIndex]
					: INDEX_NONE;

				int32 BoneIndex = INDEX_NONE;
				if (const int32* const Found = InTable.BoneByInstanceID.Find(InstanceID))
				{
					BoneIndex = *Found;
				}
				else if (bCanBindByOrdinal && FlatOrdinal < InTable.Num())
				{
					BoneIndex = InNumPlantBones + FlatOrdinal;
				}

				if (BoneIndex == INDEX_NONE)
				{
					++NumDropped;
					continue;
				}

				EntryTransforms[NumKept++] = MoveTemp(EntryTransforms[InstanceIndex]);
				EntryBones.Add(BoneIndex);
			}

			EntryTransforms.SetNum(NumKept, EAllowShrinking::No);
		}

		return NumDropped;
	}

	int32 ResolveFoliageBindBones(
		const FFoliageBoneTable& InTable,
		const int32 InNumPlantBones,
		const bool bInCreateDedicatedBones,
		const TArray<TArray<int32>>& InInstanceParentBones,
		const TArray<TArray<int32>>& InInstanceIDs,
		TArray<TArray<FTransform>>& InOutInstanceTransforms,
		TArray<TArray<int32>>& OutBindBones
	)
	{
		if (!bInCreateDedicatedBones)
		{
			OutBindBones = InInstanceParentBones;
			return 0;
		}

		return ResolveFoliageInstanceBones(InTable, InNumPlantBones, InOutInstanceTransforms, InInstanceIDs, OutBindBones);
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITOR
