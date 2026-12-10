// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintMeshQueries.h"

#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "StaticMeshResources.h"

namespace UE::MeshPaintingCore
{
	bool TryGetNumberOfLODs(UMeshComponent const& InComponent, int32& OutNumLODs)
	{
		if (const UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(&InComponent))
		{
			const UStaticMesh* StaticMesh = StaticMeshComponent->GetStaticMesh();
			if (StaticMesh != nullptr)
			{
				OutNumLODs = StaticMesh->GetNumLODs();
				return true;
			}
		}
		else if (const USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(&InComponent))
		{
			const USkeletalMesh* SkeletalMesh = SkeletalMeshComponent->GetSkeletalMeshAsset();
			if (SkeletalMesh != nullptr)
			{
				OutNumLODs = SkeletalMesh->GetLODNum();
				return true;
			}
		}

		return false;
	}

	int32 GetNumberOfLODs(UMeshComponent const& InComponent)
	{
		int32 NumLODs = 1;
		TryGetNumberOfLODs(InComponent, NumLODs);
		return NumLODs;
	}

	int32 GetNumberOfUVs(UMeshComponent const& InComponent, const int32 InLODIndex)
	{
		// Reads the render data, like the static and skeletal adapters' GetNumTexCoords, without building an adapter.
		int32 NumUVs = 0;

		if (const UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(&InComponent))
		{
			const UStaticMesh* StaticMesh = StaticMeshComponent->GetStaticMesh();
			if (StaticMesh != nullptr && StaticMesh->GetRenderData()->LODResources.IsValidIndex(InLODIndex))
			{
				NumUVs = StaticMesh->GetRenderData()->LODResources[InLODIndex].GetNumTexCoords();
			}
		}
		else if (const USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(&InComponent))
		{
			const USkeletalMesh* SkeletalMesh = SkeletalMeshComponent->GetSkeletalMeshAsset();
			if (SkeletalMesh != nullptr && SkeletalMesh->GetResourceForRendering() && SkeletalMesh->GetResourceForRendering()->LODRenderData.IsValidIndex(InLODIndex))
			{
				NumUVs = SkeletalMesh->GetResourceForRendering()->LODRenderData[InLODIndex].GetNumTexCoords();
			}
		}

		return NumUVs;
	}

	TArray<FVector> GetVerticesForLOD(UStaticMesh const& InStaticMesh, const int32 InLODIndex)
	{
		// Retrieve mesh vertices from Static mesh render data
		TArray<FVector> Vertices;
		if (InStaticMesh.GetRenderData()->LODResources.IsValidIndex(InLODIndex))
		{
			const FStaticMeshLODResources& LODModel = InStaticMesh.GetRenderData()->LODResources[InLODIndex];
			const FPositionVertexBuffer& VertexBuffer = LODModel.VertexBuffers.PositionVertexBuffer;
			const uint32 NumVertices = VertexBuffer.GetNumVertices();
			for (uint32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
			{
				Vertices.Add((FVector)VertexBuffer.VertexPosition(VertexIndex));
			}
		}
		return Vertices;
	}
}
