// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HeadMeshFromSkeletalMesh.h"

#include "CoreGlobals.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Math/UnrealMathUtility.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"

namespace UE::TextureSynthesis
{
namespace Private
{
constexpr int32 SourceLOD = 0;
constexpr int32 UVChannel = 0;

bool Fail(const FString& Message, FHeadMesh& Out, FString& OutError)
{
	Out.Reset();
	OutError = Message;
	return false;
}

bool IsFinite(const FVector3f& Value)
{
	return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y) && FMath::IsFinite(Value.Z);
}

bool IsFinite(const FVector2f& Value)
{
	return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y);
}
}

bool MakeHeadMeshFromSkeletalMesh(const USkeletalMesh* FaceMesh, FName HeadMaterialSlotName, FHeadMesh& Out, FString& OutError)
{
	using namespace Private;
	check(IsInGameThread());
	Out.Reset();
	OutError.Reset();
	const FName SlotName = HeadMaterialSlotName.IsNone() ? GetDefaultHeadMaterialSlotName() : HeadMaterialSlotName;
	if (!FaceMesh)
	{
		return Fail(TEXT("No face mesh was given."), Out, OutError);
	}

#if WITH_EDITORONLY_DATA
	// The imported model holds the shape that the sculpt tool writes; the mesh description is stale after an edit
	// (MetaHumanSkeletalMeshUtils.cpp writes FSoftSkinVertex::Position of every section, and the groom
	// conformer reads them back in UMeshConformer::GetImportModelVerticesInMeshDescOrder for the same reason).
	const FSkeletalMeshModel* ImportedModel = FaceMesh->GetImportedModel();
	if (!ImportedModel || !ImportedModel->LODModels.IsValidIndex(SourceLOD))
	{
		return Fail(FString::Printf(TEXT("%s has no imported model for LOD %d."), *FaceMesh->GetPathName(), SourceLOD), Out, OutError);
	}
	const FSkeletalMeshLODModel& LODModel = ImportedModel->LODModels[SourceLOD];
	if (LODModel.NumTexCoords <= static_cast<uint32>(UVChannel))
	{
		return Fail(FString::Printf(TEXT("LOD %d of %s has no UV channel %d."), SourceLOD, *FaceMesh->GetPathName(), UVChannel), Out, OutError);
	}

	// The material element of the head slot. MaterialSlotName is the name that gameplay code uses; the imported name
	// is the name in the source file. Both are "head_mesh_shader" on the FNv1 archetype head.
	const TArray<FSkeletalMaterial>& Materials = FaceMesh->GetMaterials();
	int32 HeadMaterialIndex = INDEX_NONE;
	for (int32 Pass = 0; Pass < 2 && HeadMaterialIndex == INDEX_NONE; ++Pass)
	{
		for (int32 Index = 0; Index < Materials.Num(); ++Index)
		{
			const FName Name = Pass == 0 ? Materials[Index].MaterialSlotName : Materials[Index].ImportedMaterialSlotName;
			if (Name != SlotName)
			{
				continue;
			}
			if (HeadMaterialIndex != INDEX_NONE)
			{
				return Fail(FString::Printf(TEXT("%s has more than one material slot named %s."), *FaceMesh->GetPathName(), *SlotName.ToString()),
							Out, OutError);
			}
			HeadMaterialIndex = Index;
		}
	}
	if (HeadMaterialIndex == INDEX_NONE)
	{
		return Fail(FString::Printf(TEXT("%s has no material slot named %s."), *FaceMesh->GetPathName(), *SlotName.ToString()), Out, OutError);
	}

	// A section's material element is its MaterialIndex, unless the LOD's material map remaps it. Bone chunking can
	// split one slot into several sections; all of them belong to the head.
	const FSkeletalMeshLODInfo* LODInfo = FaceMesh->GetLODInfo(SourceLOD);
	TArray<int32, TInlineAllocator<4>> HeadSections;
	int32 NumTriangles = 0;
	for (int32 SectionIndex = 0; SectionIndex < LODModel.Sections.Num(); ++SectionIndex)
	{
		const FSkelMeshSection& Section = LODModel.Sections[SectionIndex];
		int32 MaterialIndex = Section.MaterialIndex;
		if (LODInfo && LODInfo->LODMaterialMap.IsValidIndex(SectionIndex) && LODInfo->LODMaterialMap[SectionIndex] != INDEX_NONE)
		{
			MaterialIndex = LODInfo->LODMaterialMap[SectionIndex];
		}
		if (MaterialIndex == HeadMaterialIndex)
		{
			HeadSections.Add(SectionIndex);
			NumTriangles += static_cast<int32>(Section.NumTriangles);
		}
	}
	if (HeadSections.IsEmpty())
	{
		return Fail(FString::Printf(TEXT("LOD %d of %s has no section with material slot %s."), SourceLOD, *FaceMesh->GetPathName(),
									*SlotName.ToString()),
					Out, OutError);
	}
	if (NumTriangles <= 0)
	{
		return Fail(FString::Printf(TEXT("The %s sections of %s have no triangles."), *SlotName.ToString(), *FaceMesh->GetPathName()), Out, OutError);
	}

	Out.Positions.Reserve(NumTriangles * 3);
	Out.UVs.Reserve(NumTriangles * 3);
	for (const int32 SectionIndex : HeadSections)
	{
		const FSkelMeshSection& Section = LODModel.Sections[SectionIndex];
		const int64 FirstIndex = static_cast<int64>(Section.BaseIndex);
		const int64 IndexCount = static_cast<int64>(Section.NumTriangles) * 3;
		if (FirstIndex + IndexCount > LODModel.IndexBuffer.Num())
		{
			return Fail(FString::Printf(TEXT("Section %d of %s reaches beyond the index buffer."), SectionIndex, *FaceMesh->GetPathName()), Out,
						OutError);
		}
		// Index buffer values are LOD-wide vertex indices; the section's soft vertices start at BaseVertexIndex.
		for (int64 Corner = 0; Corner < IndexCount; ++Corner)
		{
			const int64 VertexIndex = static_cast<int64>(LODModel.IndexBuffer[static_cast<int32>(FirstIndex + Corner)]) -
									  static_cast<int64>(Section.BaseVertexIndex);
			if (VertexIndex < 0 || VertexIndex >= Section.SoftVertices.Num())
			{
				return Fail(FString::Printf(TEXT("Section %d of %s has an index outside its soft vertices."), SectionIndex,
											*FaceMesh->GetPathName()),
							Out, OutError);
			}
			const FSoftSkinVertex& Vertex = Section.SoftVertices[static_cast<int32>(VertexIndex)];
			// The normal of the vertex (TangentZ) is not read: the texture model computes the normals from the positions.
			const FVector2f UV = Vertex.UVs[UVChannel];
			if (!IsFinite(Vertex.Position) || !IsFinite(UV))
			{
				return Fail(FString::Printf(TEXT("Section %d of %s has a position or UV that is not finite."), SectionIndex,
											*FaceMesh->GetPathName()),
							Out, OutError);
			}
			Out.Positions.Add(Vertex.Position);
			Out.UVs.Add(UV);
		}
	}
	return true;
#else
	return Fail(TEXT("The imported model of a skeletal mesh exists only in editor builds."), Out, OutError);
#endif
}
}
