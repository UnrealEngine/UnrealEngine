// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HeadMeshFromRenderData.h"

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "CoreGlobals.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "HAL/PlatformProperties.h"
#include "Math/UnrealMathUtility.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Streaming/StreamableRenderResourceState.h"
#include "TextureSynthesisLog.h"
#include "UObject/ObjectKey.h"

namespace UE::TextureSynthesis
{
namespace HeadMeshFromRenderDataPrivate
{
constexpr uint32 UVChannel = 0;

bool Fail(const FString& Message, FString& OutError)
{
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

/**
 * Whether the CPU copies of the LOD's buffers still hold their data. Editor and uncooked builds keep them. A cooked
 * build frees them after the GPU upload (TResourceArray::Discard, only on cooked-data platforms outside commandlets)
 * unless the LOD was loaded with CPU access: Allow CPU Access on the LOD, or r.FreeSkeletalMeshBuffers=0. The position
 * buffer keeps its data pointer after the discard, so the pointer cannot tell; the CPU access flags can.
 */
bool HasCPUData(const FSkeletalMeshLODRenderData& LODData)
{
	const FRawStaticIndexBuffer16or32Interface* IndexBuffer = LODData.MultiSizeIndexContainer.GetIndexBuffer();
	if (!IndexBuffer || !LODData.StaticVertexBuffers.PositionVertexBuffer.GetVertexData()
		|| !LODData.StaticVertexBuffers.StaticMeshVertexBuffer.GetTexCoordData())
	{
		return false;
	}
	if (IndexBuffer->GetResourceDataSize() < IndexBuffer->Num() * static_cast<int32>(LODData.MultiSizeIndexContainer.GetDataTypeSize()))
	{
		return false;
	}
	if (FPlatformProperties::RequiresCookedData() && !IsRunningCommandlet())
	{
		return IndexBuffer->GetNeedsCPUAccess() && LODData.StaticVertexBuffers.PositionVertexBuffer.GetAllowCPUAccess()
			&& LODData.StaticVertexBuffers.StaticMeshVertexBuffer.GetAllowCPUAccess();
	}
	return true;
}
}

FName GetDefaultHeadMaterialSlotName()
{
	static const FName SlotName(DefaultHeadMaterialSlotName);
	return SlotName;
}

bool MakeHeadMeshFromRenderData(
	const USkeletalMesh* InFaceMesh,
	FName InHeadMaterialSlotName,
	int32 InLODIndex,
	FHeadMesh& OutHeadMesh,
	bool& bOutFullPrecisionUVs,
	FString& OutError)
{
	using namespace HeadMeshFromRenderDataPrivate;
	const FName SlotName = InHeadMaterialSlotName.IsNone() ? GetDefaultHeadMaterialSlotName() : InHeadMaterialSlotName;
	if (!InFaceMesh)
	{
		return Fail(TEXT("No face mesh was given."), OutError);
	}
	if (!IsInGameThread())
	{
		return Fail(TEXT("MakeHeadMeshFromRenderData must run on the game thread."), OutError);
	}

	const FSkeletalMeshRenderData* RenderData = InFaceMesh->GetResourceForRendering();
	if (!RenderData || !RenderData->LODRenderData.IsValidIndex(InLODIndex))
	{
		return Fail(FString::Printf(TEXT("%s has no render data for LOD %d."), *InFaceMesh->GetPathName(), InLODIndex), OutError);
	}
	// The game thread's streaming state (CurrentFirstLODIdx belongs to the render thread). The later of the resident and
	// the requested first LOD: a LOD that streams in is not readable yet, and one that streams out may be freed meanwhile.
	const FStreamableRenderResourceState StreamingState = InFaceMesh->GetStreamableResourceState();
	const int32 FirstReadableLOD = StreamingState.IsValid() ? FMath::Max(StreamingState.ResidentFirstLODIdx(), StreamingState.RequestedFirstLODIdx()) : 0;
	if (InLODIndex < FirstReadableLOD)
	{
		return Fail(FString::Printf(TEXT("LOD %d of %s is not resident, or is streaming in or out (the first LOD resident after the streaming is %d)."), InLODIndex,
									*InFaceMesh->GetPathName(), FirstReadableLOD), OutError);
	}
	const FSkeletalMeshLODRenderData& LODData = RenderData->LODRenderData[InLODIndex];
	if (!HasCPUData(LODData))
	{
		return Fail(FString::Printf(TEXT("The render data of LOD %d of %s has no CPU copy of its vertex and index buffers. Enable Allow CPU Access on that LOD of the mesh (or set r.FreeSkeletalMeshBuffers=0)."),
									InLODIndex, *InFaceMesh->GetPathName()), OutError);
	}
	const FPositionVertexBuffer& PositionBuffer = LODData.StaticVertexBuffers.PositionVertexBuffer;
	const FStaticMeshVertexBuffer& VertexBuffer = LODData.StaticVertexBuffers.StaticMeshVertexBuffer;
	if (VertexBuffer.GetNumTexCoords() <= UVChannel)
	{
		return Fail(FString::Printf(TEXT("LOD %d of %s has no UV channel %u."), InLODIndex, *InFaceMesh->GetPathName(), UVChannel), OutError);
	}

	// The material element of the head slot, with the rules of MakeHeadMeshFromSkeletalMesh. The imported slot name is
	// editor-only data.
	const TArray<FSkeletalMaterial>& Materials = InFaceMesh->GetMaterials();
	int32 HeadMaterialIndex = INDEX_NONE;
	constexpr int32 NumSlotNamePasses = WITH_EDITORONLY_DATA ? 2 : 1;
	for (int32 Pass = 0; Pass < NumSlotNamePasses && HeadMaterialIndex == INDEX_NONE; ++Pass)
	{
		for (int32 Index = 0; Index < Materials.Num(); ++Index)
		{
#if WITH_EDITORONLY_DATA
			const FName Name = Pass == 0 ? Materials[Index].MaterialSlotName : Materials[Index].ImportedMaterialSlotName;
#else
			const FName Name = Materials[Index].MaterialSlotName;
#endif
			if (Name != SlotName)
			{
				continue;
			}
			if (HeadMaterialIndex != INDEX_NONE)
			{
				return Fail(FString::Printf(TEXT("%s has more than one material slot named %s."), *InFaceMesh->GetPathName(), *SlotName.ToString()), OutError);
			}
			HeadMaterialIndex = Index;
		}
	}
	if (HeadMaterialIndex == INDEX_NONE)
	{
		return Fail(FString::Printf(TEXT("%s has no material slot named %s."), *InFaceMesh->GetPathName(), *SlotName.ToString()), OutError);
	}

	// Render sections are built one to one from the imported model's sections, so the LOD material map indexes them
	// the same way.
	const FSkeletalMeshLODInfo* LODInfo = InFaceMesh->GetLODInfo(InLODIndex);
	TArray<int32, TInlineAllocator<4>> HeadSections;
	int64 NumTriangles = 0;
	for (int32 SectionIndex = 0; SectionIndex < LODData.RenderSections.Num(); ++SectionIndex)
	{
		const FSkelMeshRenderSection& Section = LODData.RenderSections[SectionIndex];
		if (Section.bDisabled)
		{
			continue;
		}

		int32 MaterialIndex = Section.MaterialIndex;
		if (LODInfo && LODInfo->LODMaterialMap.IsValidIndex(SectionIndex) && LODInfo->LODMaterialMap[SectionIndex] != INDEX_NONE)
		{
			MaterialIndex = LODInfo->LODMaterialMap[SectionIndex];
		}
		if (MaterialIndex == HeadMaterialIndex)
		{
			HeadSections.Add(SectionIndex);
			NumTriangles += static_cast<int64>(Section.NumTriangles);
		}
	}
	if (HeadSections.IsEmpty())
	{
		return Fail(FString::Printf(TEXT("LOD %d of %s has no section with material slot %s."), InLODIndex, *InFaceMesh->GetPathName(), *SlotName.ToString()), OutError);
	}
	if (NumTriangles <= 0 || NumTriangles * 3 > MAX_int32)
	{
		return Fail(FString::Printf(TEXT("The %s sections of %s have no triangles or too many."), *SlotName.ToString(), *InFaceMesh->GetPathName()), OutError);
	}

	const FRawStaticIndexBuffer16or32Interface& IndexBuffer = *LODData.MultiSizeIndexContainer.GetIndexBuffer();
	const int64 NumIndices = IndexBuffer.Num();
	const int64 NumVertices = FMath::Min<int64>(PositionBuffer.GetNumVertices(), VertexBuffer.GetNumVertices());
	FHeadMesh Head;
	Head.Positions.Reserve(static_cast<int32>(NumTriangles * 3));
	Head.UVs.Reserve(static_cast<int32>(NumTriangles * 3));
	for (const int32 SectionIndex : HeadSections)
	{
		const FSkelMeshRenderSection& Section = LODData.RenderSections[SectionIndex];
		const int64 FirstIndex = static_cast<int64>(Section.BaseIndex);
		const int64 IndexCount = static_cast<int64>(Section.NumTriangles) * 3;
		if (FirstIndex + IndexCount > NumIndices)
		{
			return Fail(FString::Printf(TEXT("Section %d of %s reaches beyond the index buffer."), SectionIndex, *InFaceMesh->GetPathName()), OutError);
		}
		// Index buffer values are LOD-wide vertex indices; a section's vertices are BaseVertexIndex to BaseVertexIndex + NumVertices.
		const int64 SectionFirstVertex = static_cast<int64>(Section.BaseVertexIndex);
		const int64 SectionEndVertex = FMath::Min<int64>(SectionFirstVertex + static_cast<int64>(Section.NumVertices), NumVertices);
		for (int64 Corner = 0; Corner < IndexCount; ++Corner)
		{
			const int64 VertexIndex = static_cast<int64>(IndexBuffer.Get(static_cast<uint32>(FirstIndex + Corner)));
			if (VertexIndex < SectionFirstVertex || VertexIndex >= SectionEndVertex)
			{
				return Fail(FString::Printf(TEXT("Section %d of %s has an index outside its vertices."), SectionIndex, *InFaceMesh->GetPathName()), OutError);
			}
			const FVector3f Position = PositionBuffer.VertexPosition(static_cast<uint32>(VertexIndex));
			const FVector2f UV = VertexBuffer.GetVertexUV(static_cast<uint32>(VertexIndex), UVChannel);
			if (!IsFinite(Position) || !IsFinite(UV))
			{
				return Fail(FString::Printf(TEXT("Section %d of %s has a position or UV that is not finite."), SectionIndex, *InFaceMesh->GetPathName()), OutError);
			}
			Head.Positions.Add(Position);
			Head.UVs.Add(UV);
		}
	}
	OutHeadMesh = MoveTemp(Head);
	bOutFullPrecisionUVs = VertexBuffer.GetUseFullPrecisionUVs();
	return true;
}

bool MakeHeadMeshFromRenderData(
	const USkeletalMesh* InFaceMesh,
	FName InHeadMaterialSlotName,
	FHeadMesh& OutHeadMesh,
	FString& OutError)
{
	constexpr int32 LODIndex = 0;
	bool bFullPrecisionUVs = true;
	if (!MakeHeadMeshFromRenderData(InFaceMesh, InHeadMaterialSlotName, LODIndex, OutHeadMesh, bFullPrecisionUVs, OutError))
	{
		return false;
	}
	// Game thread only, as checked above; hosts call this on every head change, so the warning is kept to one per mesh.
	static TSet<FObjectKey> WarnedMeshes;
	if (!bFullPrecisionUVs && !WarnedMeshes.Contains(FObjectKey(InFaceMesh)))
	{
		WarnedMeshes.Add(FObjectKey(InFaceMesh));
		UE_LOGF(LogTextureSynthesis, Warning,
			"LOD %d of %ls stores its UVs as 16-bit floats; the head and its texture differ from the editor's. Enable Use Full Precision UVs in the build settings of that LOD.",
			LODIndex, *InFaceMesh->GetPathName());
	}
	return true;
}
}
