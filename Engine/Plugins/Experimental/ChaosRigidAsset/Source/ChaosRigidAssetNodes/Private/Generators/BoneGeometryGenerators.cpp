// Copyright Epic Games, Inc. All Rights Reserved.

#include "Generators/BoneGeometryGenerators.h"
#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowNodeFactory.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Engine/SkeletalMesh.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "Rendering/PositionVertexBuffer.h"
#include "Rendering/StaticMeshVertexBuffer.h"

namespace UE::Dataflow
{
	void RegisterBoneGeometryGeneratorNodes()
	{
		// Body Generators
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FMakeBoxBoneGeometryGenerator);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FMakeSphereBoneGeometryGenerator);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FMakeCapsuleBoneGeometryGenerator);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FMakeConvexBoneGeometryGenerator);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void FMakeBoxBoneGeometryGenerator::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if(Out->IsA(&Generator))
	{
		TObjectPtr<UBoneGeometryGenerator> OutGenerator = CastChecked<UBoneGeometryGenerator>(StaticDuplicateObject(Generator, GetTransientPackage()));
		SetValue(Context, OutGenerator, &Generator);
	}
}

void FMakeBoxBoneGeometryGenerator::Register()
{
	AddOutputs(Generator);

	Generator = NewObject<UBoneGeometryGenerator_Box>(GetOwner());
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void FMakeSphereBoneGeometryGenerator::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if(Out->IsA(&Generator))
	{
		TObjectPtr<UBoneGeometryGenerator> OutGenerator = CastChecked<UBoneGeometryGenerator>(StaticDuplicateObject(Generator, GetTransientPackage()));
		SetValue(Context, OutGenerator, &Generator);
	}
}

void FMakeSphereBoneGeometryGenerator::Register()
{
	AddOutputs(Generator);

	Generator = NewObject<UBoneGeometryGenerator_Sphere>(GetOwner());
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void FMakeCapsuleBoneGeometryGenerator::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if(Out->IsA(&Generator))
	{
		TObjectPtr<UBoneGeometryGenerator> OutGenerator = CastChecked<UBoneGeometryGenerator>(StaticDuplicateObject(Generator, GetTransientPackage()));
		SetValue(Context, OutGenerator, &Generator);
	}
}

void FMakeCapsuleBoneGeometryGenerator::Register()
{
	AddOutputs(Generator);

	Generator = NewObject<UBoneGeometryGenerator_Capsule>(GetOwner());
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void FMakeConvexBoneGeometryGenerator::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if(Out->IsA(&Generator))
	{
		TObjectPtr<UBoneGeometryGenerator> OutGenerator = CastChecked<UBoneGeometryGenerator>(StaticDuplicateObject(Generator, GetTransientPackage()));
		SetValue(Context, OutGenerator, &Generator);
	}
}

void FMakeConvexBoneGeometryGenerator::Register()
{
	AddOutputs(Generator);

	Generator = NewObject<UBoneGeometryGenerator_Convex>(GetOwner());
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * Data extracted from an LOD for body generation
 */
struct FBoneVertData
{
	TArray<FVector3f> Positions;
	TArray<FVector3f> Normals;
	TArray<float> Weights;
};

FBoneVertData GetBoneVertexData(FName BoneName, USkeletalMesh* Mesh, int32 Lod, EVertexSelectMode Mode)
{
	if(!Mesh)
	{
		return {};
	}

	const FSkeletalMeshRenderData* MeshRenderData = Mesh->GetResourceForRendering();
	if(!MeshRenderData || !MeshRenderData->LODRenderData.IsValidIndex(Lod))
	{
		return {};
	}

	FBoneVertData Result;

	// Make sure we have initialised the mesh in order to get vertex data
	Mesh->CalculateInvRefMatrices();
	const FReferenceSkeleton& RefSkeleton = Mesh->GetRefSkeleton();
	const FSkeletalMeshLODRenderData& LodData = MeshRenderData->LODRenderData[Lod];

	constexpr float WeightsToFloatMult = (1.0f / 65535.0f);
	const FSkinWeightVertexBuffer* Weights = LodData.GetSkinWeightVertexBuffer();
	check(Weights);

	// Mesh buffer for normals, position buffer for positions
	const FStaticMeshVertexBuffer& MeshVertexBuffer = LodData.StaticVertexBuffers.StaticMeshVertexBuffer;
	const FPositionVertexBuffer& Positions = LodData.StaticVertexBuffers.PositionVertexBuffer;

	const uint32 NumLodVerts = Weights->GetNumVertices();
	const uint32 MaxInfluences = LodData.GetVertexBufferMaxBoneInfluences();

	if(MaxInfluences == 0)
	{
		return {};
	}

	const int32 NumSections = LodData.RenderSections.Num();

	for(int32 SectionIndex = 0; SectionIndex < NumSections; ++SectionIndex)
	{
		const FSkelMeshRenderSection& Section = LodData.RenderSections[SectionIndex];
		const uint32 SectionMaxInfluences = Section.MaxBoneInfluences;

		for(uint32 VertIndex = Section.BaseVertexIndex; VertIndex < Section.BaseVertexIndex + Section.NumVertices; ++VertIndex)
		{
			if(Mode == EVertexSelectMode::Any)
			{
				for(uint32 InfluenceIndex = 0; InfluenceIndex < SectionMaxInfluences; InfluenceIndex++)
				{
					const uint32 RenderBoneIndex = Weights->GetBoneIndex(VertIndex, InfluenceIndex);
					const uint32 MeshBoneIndex = Section.BoneMap[RenderBoneIndex];

					uint16 BoneWeight = Weights->GetBoneWeight(VertIndex, InfluenceIndex);

					if(BoneWeight > 0 && RefSkeleton.GetBoneName(MeshBoneIndex) == BoneName)
					{
						const FMatrix44f& RefMatrix = Mesh->GetRefBasesInvMatrix()[MeshBoneIndex];

						Result.Positions.Add(RefMatrix.TransformPosition(Positions.VertexPosition(VertIndex)));
						Result.Normals.Add(RefMatrix.TransformVector(MeshVertexBuffer.VertexTangentZ(VertIndex)));
						Result.Weights.Add(BoneWeight * WeightsToFloatMult);

						// Vertex will only have one influence for a given bone, skip the rest
						break;
					}
				}
			}
			else
			{
				int32 MaxInfluenceIndex = 0;
				uint16 MaxInfluence = Weights->GetBoneWeight(VertIndex, 0);
				for(uint32 InfluenceIndex = 1; InfluenceIndex < SectionMaxInfluences; InfluenceIndex++)
				{
					uint16 BoneWeight = Weights->GetBoneWeight(VertIndex, InfluenceIndex);

					if(BoneWeight > MaxInfluence)
					{
						MaxInfluenceIndex = InfluenceIndex;
						MaxInfluence = BoneWeight;
					}
				}

				const uint32 RenderBoneIndex = Weights->GetBoneIndex(VertIndex, MaxInfluenceIndex);
				const uint32 MeshBoneIndex = Section.BoneMap[RenderBoneIndex];

				if(RefSkeleton.GetBoneName(MeshBoneIndex) == BoneName)
				{
					const FMatrix44f& RefMatrix = Mesh->GetRefBasesInvMatrix()[MeshBoneIndex];

					Result.Positions.Add(RefMatrix.TransformPosition(Positions.VertexPosition(VertIndex)));
					Result.Normals.Add(RefMatrix.TransformVector(MeshVertexBuffer.VertexTangentZ(VertIndex)));
					Result.Weights.Add(MaxInfluence * WeightsToFloatMult);
				}
			}
		}
	}

	return Result;
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TArray<UE::Chaos::RigidAsset::FSimpleGeometry> UBoneGeometryGenerator_Box::Build(FRigidAssetBoneSelection Bones)
{
	return {};
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TArray<UE::Chaos::RigidAsset::FSimpleGeometry> UBoneGeometryGenerator_Sphere::Build(FRigidAssetBoneSelection Bones)
{
	if(!Bones.Mesh || !Bones.Skeleton)
	{
		return {};
	}

	TArray<UE::Chaos::RigidAsset::FSimpleGeometry> Result;

	for(const FRigidAssetBoneInfo& Bone : Bones.SelectedBones)
	{
		FBoneVertData BoneVerts = GetBoneVertexData(Bone.Name, Bones.Mesh, BaseSettings.SourceLod, BaseSettings.VertexMode);

		if(BoneVerts.Positions.Num() == 0)
		{
			// No influences, make a small sphere and warn
			// #TODO pass context through for dataflow warnings
			Result.AddDefaulted();
			Result.Last().GeometryElement = MakeShared<FKSphereElem>(5.0f);
			continue;
		}

		FVector2f AxisIntervals[] =
		{
			{std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest()},
			{std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest()},
			{std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest()}
		};

		for(const FVector3f& Position : BoneVerts.Positions)
		{
			AxisIntervals[0] = { FMath::Min(AxisIntervals[0][0], Position[0]), FMath::Max(AxisIntervals[0][1], Position[0]) };
			AxisIntervals[1] = { FMath::Min(AxisIntervals[1][0], Position[1]), FMath::Max(AxisIntervals[1][1], Position[1]) };
			AxisIntervals[2] = { FMath::Min(AxisIntervals[2][0], Position[2]), FMath::Max(AxisIntervals[2][1], Position[2]) };
		}

		const FVector3f SphereCentre(
			(AxisIntervals[0][0] + AxisIntervals[0][1]) * 0.5f,
			(AxisIntervals[1][0] + AxisIntervals[1][1]) * 0.5f,
			(AxisIntervals[2][0] + AxisIntervals[2][1]) * 0.5f
		);

		const float SphereRadius = FMath::Max(AxisIntervals[0][1] - AxisIntervals[0][0], AxisIntervals[1][1] - AxisIntervals[1][0], AxisIntervals[2][1] - AxisIntervals[2][0]);

		Result.AddDefaulted();
		Result.Last().GeometryElement = MakeShared<FKSphereElem>(SphereRadius);
	}

	return Result;
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TArray<UE::Chaos::RigidAsset::FSimpleGeometry> UBoneGeometryGenerator_Capsule::Build(FRigidAssetBoneSelection Bones)
{
	return {};
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TArray<UE::Chaos::RigidAsset::FSimpleGeometry> UBoneGeometryGenerator_Convex::Build(FRigidAssetBoneSelection Bones)
{
	return {};
}
