// Copyright Epic Games, Inc. All Rights Reserved.

#include "VEUVSplitMesh.h"
#include "VEUVGeometry.h"
#include "VEUVCharting.h"

static void SplitFacesInternal(
	VEUV::FVoxelGrid& Grid,
	const VEUV::FEigenMesh& InMesh,
	VEUV::FEigenMesh& OutMesh,
	bool bIsVoxelSplit,
	const VEUV::FGlobalSolveContext* SolveContext,
	TArray<int32>* OutVertexVoxelIndices,
	TArray<VEUV::FVertexSource>* OutVertexSources)
{
	TArray<int32> VertexRemap;
	VertexRemap.SetNumUninitialized(InMesh.Vertices.Num());
	
	// Init remapping
	for (int32& Idx : VertexRemap)
	{
		Idx = INDEX_NONE;
	}

	// Helper, pulls a vertex and its relevant attributes
	auto PullVertex = [&](int32 SourceIndex, int32 VoxelIndex) -> int32
	{
		// If remapped, just reuse
		if (VertexRemap[SourceIndex] != INDEX_NONE)
		{
			return VertexRemap[SourceIndex];
		}

		// Set remap
		int32 Index = OutMesh.Vertices.Num();
		VertexRemap[SourceIndex] = Index;
			
		// Append attributes
		OutMesh.Vertices.Add(InMesh.Vertices[SourceIndex]);
			
		// Append voxel association
		if (OutVertexVoxelIndices)
		{
			OutVertexVoxelIndices->Add(VoxelIndex);
		}
		
		// Append identity vertex source
		if (OutVertexSources)
		{
			VEUV::FVertexSource Src;
			Src.Vertices[0] = SourceIndex;
			Src.Weights[0] = 1.0f;
			OutVertexSources->Add(Src);
		}
		
		return Index;
	};

	TArray<int32> OverlappingVoxels;

	// Visit all faces
	for (int32 FaceIndex = 0; FaceIndex < InMesh.Faces.Num(); FaceIndex++)
	{
		const Eigen::Vector3i& Face = InMesh.Faces[FaceIndex];
		const Eigen::Vector3f& P0 = InMesh.Vertices[Face.x()];
		const Eigen::Vector3f& P1 = InMesh.Vertices[Face.y()];
		const Eigen::Vector3f& P2 = InMesh.Vertices[Face.z()];

		// Find all overlapping voxels
		OverlappingVoxels.Reset();
		Grid.FindOverlappingVoxels(P0, P1, P2, OverlappingVoxels);

		// If a single one, just append it
		if (OverlappingVoxels.Num() <= 1)
		{
			// Just for safety, lack of association shouldn't erase it
			int32 VoxelIndex = OverlappingVoxels.Num() == 1 ? OverlappingVoxels[0] : INDEX_NONE;
			
			// Create association
			if (bIsVoxelSplit && VoxelIndex != INDEX_NONE)
			{
				VEUV::FVoxelData& Voxel = Grid.Voxels[VoxelIndex];
				Voxel.Faces.Add(OutMesh.Faces.Num());
			}
			
			// Pull in relevant attributes by its face
			OutMesh.Faces.Add(Eigen::Vector3i(
				PullVertex(Face.x(), VoxelIndex),
				PullVertex(Face.y(), VoxelIndex),
				PullVertex(Face.z(), VoxelIndex)
			));
			
			continue;
		}

		// Just because we have multiple voxels doesn't mean they aren't a single chart
		if (!bIsVoxelSplit && SolveContext)
		{
			bool bSameChart = true;
			
			// Assume its first chart
			int32 BaseChart = SolveContext->VoxelChartIndices.IsValidIndex(OverlappingVoxels[0]) ? SolveContext->VoxelChartIndices[OverlappingVoxels[0]] : INDEX_NONE;

			// Do a linear check on all subsequent voxels
			for (int32 i = 1; i < OverlappingVoxels.Num(); i++)
			{
				int32 Chart = SolveContext->VoxelChartIndices.IsValidIndex(OverlappingVoxels[i]) ? SolveContext->VoxelChartIndices[OverlappingVoxels[i]] : INDEX_NONE;
				if (Chart != BaseChart)
				{
					bSameChart = false;
					break;
				}
			}

			// If the same, accept as is
			if (bSameChart)
			{
				int32 VoxelIndex = OverlappingVoxels[0];
			
				// Pull in relevant attributes by its face
				OutMesh.Faces.Add(Eigen::Vector3i(
					PullVertex(Face.x(), VoxelIndex),
					PullVertex(Face.y(), VoxelIndex),
					PullVertex(Face.z(), VoxelIndex)
				));
				
				continue;
			}
		}

		// TODO: We need to split on the seam voxel, not blindly on all voxels...
		for (int32 VoxelIndex : OverlappingVoxels)
		{
			VEUV::FVoxelData& Voxel = Grid.Voxels[VoxelIndex];

			int32 BaseFaceCount = OutMesh.Faces.Num();
			int32 BaseVertexCount = OutMesh.Vertices.Num();
			
			// Triangulate the clipped vertex
			VEUV::Geometry::ClipTriangleToVoxelAndTriangulate(
				P0, P1, P2,
				Voxel.LogicalMin, Voxel.LogicalMax, OutMesh.Vertices, OutMesh.Faces
			);

			if (OutVertexVoxelIndices)
			{
				OutVertexVoxelIndices->SetNum(OutMesh.Vertices.Num());
			}
			
			if (OutVertexSources)
			{
				OutVertexSources->SetNum(OutMesh.Vertices.Num());
			}
			
			if (bIsVoxelSplit)
			{
				for (int32 AppendFaceIndex = BaseFaceCount; AppendFaceIndex < OutMesh.Faces.Num(); AppendFaceIndex++)
				{
					Voxel.Faces.Add(AppendFaceIndex);
				}
			}
			
			for (int32 AppendVertexIndex = BaseVertexCount; AppendVertexIndex < OutMesh.Vertices.Num(); AppendVertexIndex++)
			{
				// Append associations for new triangles
				if (OutVertexVoxelIndices)
				{
					(*OutVertexVoxelIndices)[AppendVertexIndex] = VoxelIndex;
				}

				// Append sources for new triangles
				if (OutVertexSources)
				{
					Eigen::Vector3f Bary = VEUV::Geometry::GetBarycentrics(OutMesh.Vertices[AppendVertexIndex], P0, P1, P2);
					VEUV::FVertexSource& Src = (*OutVertexSources)[AppendVertexIndex];
					Src.Vertices[0] = Face.x();
					Src.Vertices[1] = Face.y();
					Src.Vertices[2] = Face.z();
					Src.Weights[0] = Bary.x();
					Src.Weights[1] = Bary.y();
					Src.Weights[2] = Bary.z();
				}
			}
		}
	}
}

void VEUV::FSplitMesh::SplitByVoxels(
	FVoxelGrid& Grid,
	const FEigenMesh& InMesh,
	FEigenMesh& OutMesh,
	TArray<int32>& OutVertexVoxelIndices,
	TArray<FVertexSource>& OutVertexSources)
{
	SplitFacesInternal(
		Grid, 
		InMesh, OutMesh,
		true, nullptr,
		&OutVertexVoxelIndices, &OutVertexSources
	);
}

void VEUV::FSplitMesh::SplitByChartSeams(
	FVoxelGrid& Grid,
	const FGlobalSolveContext& SolveContext,
	const FEigenMesh& InMesh,
	FEigenMesh& OutMesh,
	TArray<int32>& OutVertexVoxelIndices,
	TArray<FVertexSource>& OutVertexSources)
{
	SplitFacesInternal(
		Grid, 
		InMesh, OutMesh,
		false, &SolveContext,
		&OutVertexVoxelIndices, &OutVertexSources
	);
}
