// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/GroomTestUtils.h"

#include "Animation/Skeleton.h"
#include "BoneWeights.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "GroomAsset.h"
#include "GroomBindingAsset.h"
#include "GroomBindingCompiler.h"
#include "GroomImportOptions.h"
#include "HairAttributes.h"
#include "HairStrandsImporter.h"
#include "MeshDescription.h"
#include "Misc/Guid.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "SkeletalMeshAttributes.h"
#include "SkinnedAssetCompiler.h"
#include "UObject/Package.h"

namespace UE::Groom::Test
{
	static const FName RootBoneName(TEXT("Root"));
	static const FName MaterialSlotName(TEXT("Default"));

	FVector2f MakeDDCSalt()
	{
		const FGuid Guid = FGuid::NewGuid();
		return FVector2f(float(Guid.A & 0xFFFF) / 65536.0f, float(Guid.B & 0xFFFF) / 65536.0f);
	}

	FHairDescription MakeHairDescription(TConstArrayView<int32> CurveVertexCounts, const FVector2f& Offset, float RowSpacingY)
	{
		FHairDescription HairDescription;
		for (int32 CurveIndex = 0; CurveIndex < CurveVertexCounts.Num(); ++CurveIndex)
		{
			const int32 VertexCount = CurveVertexCounts[CurveIndex];
			const FStrandID StrandID = HairDescription.AddStrand();
			SetHairStrandAttribute(HairDescription, StrandID, HairAttribute::Strand::VertexCount, VertexCount);
			SetHairStrandAttribute(HairDescription, StrandID, HairAttribute::Strand::Width, 0.01f);
			for (int32 VertexIndex = 0; VertexIndex < VertexCount; ++VertexIndex)
			{
				const FVertexID VertexID = HairDescription.AddVertex();
				SetHairVertexAttribute(HairDescription, VertexID, HairAttribute::Vertex::Position, FVector3f(float(CurveIndex) + Offset.X, float(CurveIndex % 2) * RowSpacingY + Offset.Y, float(VertexIndex)));
			}
		}
		return HairDescription;
	}

	UGroomAsset* CreateGroomAsset(FHairDescription&& HairDescription)
	{
		UGroomImportOptions* ImportOptions = NewObject<UGroomImportOptions>(GetTransientPackage());
		ImportOptions->InterpolationSettings.SetNum(1);

		const FHairImportContext ImportContext(ImportOptions, GetTransientPackage(), UGroomAsset::StaticClass(), MakeUniqueObjectName(GetTransientPackage(), UGroomAsset::StaticClass()), RF_Transient);
		return FHairStrandsImporter::ImportHair(ImportContext, HairDescription);
	}

	/** Grid of Resolution x Resolution quads in [-Extent, Extent]^2 at Z = 0, fully weighted to the root bone. */
	static FMeshDescription MakeGridMeshDescription(int32 Resolution, float Extent, const FVector2f& Offset)
	{
		FMeshDescription MeshDescription;
		FSkeletalMeshAttributes Attributes(MeshDescription);
		Attributes.Register();

		const FBoneID BoneID = Attributes.CreateBone();
		Attributes.GetBoneNames().Set(BoneID, RootBoneName);
		Attributes.GetBoneParentIndices().Set(BoneID, INDEX_NONE);
		Attributes.GetBonePoses().Set(BoneID, FTransform::Identity);

		const FPolygonGroupID PolygonGroupID = MeshDescription.CreatePolygonGroup();
		Attributes.GetPolygonGroupMaterialSlotNames().Set(PolygonGroupID, MaterialSlotName);

		TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
		TVertexInstanceAttributesRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
		TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
		TVertexInstanceAttributesRef<FVector3f> Tangents = Attributes.GetVertexInstanceTangents();
		TVertexInstanceAttributesRef<float> BinormalSigns = Attributes.GetVertexInstanceBinormalSigns();

		const int32 RowVertexCount = Resolution + 1;
		TArray<FVertexInstanceID> VertexInstances;
		VertexInstances.Reserve(RowVertexCount * RowVertexCount);
		for (int32 Y = 0; Y < RowVertexCount; ++Y)
		{
			for (int32 X = 0; X < RowVertexCount; ++X)
			{
				const FVector2f UV(float(X) / Resolution, float(Y) / Resolution);
				const FVertexID VertexID = MeshDescription.CreateVertex();
				Positions[VertexID] = FVector3f((UV.X * 2.0f - 1.0f) * Extent + Offset.X, (UV.Y * 2.0f - 1.0f) * Extent + Offset.Y, 0.0f);

				const FVertexInstanceID InstanceID = MeshDescription.CreateVertexInstance(VertexID);
				UVs.Set(InstanceID, 0, UV);
				Normals[InstanceID] = FVector3f(0.0f, 0.0f, 1.0f);
				Tangents[InstanceID] = FVector3f(1.0f, 0.0f, 0.0f);
				BinormalSigns[InstanceID] = 1.0f;
				VertexInstances.Add(InstanceID);
			}
		}

		for (int32 Y = 0; Y < Resolution; ++Y)
		{
			for (int32 X = 0; X < Resolution; ++X)
			{
				const FVertexInstanceID I00 = VertexInstances[Y * RowVertexCount + X];
				const FVertexInstanceID I10 = VertexInstances[Y * RowVertexCount + X + 1];
				const FVertexInstanceID I01 = VertexInstances[(Y + 1) * RowVertexCount + X];
				const FVertexInstanceID I11 = VertexInstances[(Y + 1) * RowVertexCount + X + 1];
				MeshDescription.CreateTriangle(PolygonGroupID, { I00, I11, I10 });
				MeshDescription.CreateTriangle(PolygonGroupID, { I00, I01, I11 });
			}
		}

		FSkinWeightsVertexAttributesRef SkinWeights = Attributes.GetVertexSkinWeights();
		const UE::AnimationCore::FBoneWeight RootWeight(0, 1.0f);
		for (const FVertexID VertexID : MeshDescription.Vertices().GetElementIDs())
		{
			SkinWeights.Set(VertexID, MakeArrayView(&RootWeight, 1));
		}

		return MeshDescription;
	}

	USkeletalMesh* CreateSkeletalMesh(int32 NumLODs)
	{
		check(NumLODs > 0);

		FReferenceSkeleton RefSkeleton;
		USkeleton* Skeleton = NewObject<USkeleton>(GetTransientPackage(), NAME_None, RF_Transient);
		{
			FReferenceSkeletonModifier Modifier(Skeleton);
			Modifier.Add(FMeshBoneInfo(RootBoneName, RootBoneName.ToString(), INDEX_NONE), FTransform::Identity);
		}
		{
			FReferenceSkeletonModifier Modifier(RefSkeleton, Skeleton);
			Modifier.Add(FMeshBoneInfo(RootBoneName, RootBoneName.ToString(), INDEX_NONE), FTransform::Identity);
		}

		USkeletalMesh* Mesh = NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient);
		Mesh->PreEditChange(nullptr);
		Mesh->SetSkeleton(Skeleton);
		Mesh->SetRefSkeleton(RefSkeleton);
		Mesh->CalculateInvRefMatrices();

		FSkeletalMaterial Material;
		Material.MaterialSlotName = MaterialSlotName;
		Material.ImportedMaterialSlotName = MaterialSlotName;
		Mesh->SetMaterials({ Material });

		constexpr float Extent = 64.0f;
		const FVector2f Salt = MakeDDCSalt();
		for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
		{
			FSkeletalMeshLODInfo& LODInfo = Mesh->AddLODInfo();
			LODInfo.BuildSettings.bRecomputeNormals = false;
			LODInfo.BuildSettings.bRecomputeTangents = false;
			Mesh->GetImportedModel()->LODModels.Add(new FSkeletalMeshLODModel());
			Mesh->CreateMeshDescription(LODIndex, MakeGridMeshDescription(FMath::Max(1, 8 >> LODIndex), Extent, Salt));
			Mesh->CommitMeshDescription(LODIndex);
		}

		Mesh->PostEditChange();
		FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });
		return Mesh;
	}

	UStaticMesh* CreateStaticMesh()
	{
		UStaticMesh* Mesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
		Mesh->GetStaticMaterials().Add(FStaticMaterial(nullptr, MaterialSlotName, MaterialSlotName));
		const FMeshDescription MeshDescription = MakeGridMeshDescription(2, 4.0f, MakeDDCSalt());
		Mesh->BuildFromMeshDescriptions({ &MeshDescription });
		return Mesh;
	}

	UGroomBindingAsset* CreateBinding(UGroomAsset* Groom, USkeletalMesh* TargetMesh)
	{
		UGroomBindingAsset* Binding = NewObject<UGroomBindingAsset>(GetTransientPackage(), NAME_None, RF_Transient);
		Binding->SetGroomBindingType(EGroomBindingMeshType::SkeletalMesh);
		Binding->SetGroom(Groom);
		Binding->SetTargetSkeletalMesh(TargetMesh);
		return Binding;
	}

	EBuildOutcome BuildBinding(UGroomBindingAsset* Binding)
	{
		// Shared so a late completion (e.g. deferred on pending dependencies) never writes to a dead stack slot
		TSharedRef<EBuildOutcome> Outcome = MakeShared<EBuildOutcome>(EBuildOutcome::NotCompleted);
		Binding->Build(FOnGroomBindingAssetBuildCompleteNative::CreateLambda([Outcome](UGroomBindingAsset*, EGroomBindingAssetBuildResult InResult)
		{
			*Outcome = InResult == EGroomBindingAssetBuildResult::Succeeded ? EBuildOutcome::Succeeded : EBuildOutcome::Failed;
		}));
		FGroomBindingCompilingManager::Get().FinishCompilation({ Binding });
		return *Outcome;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
