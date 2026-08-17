// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Topology/Edge.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "HAL/Platform.h"

#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace JOULE
{
	/** TODO: Consider removing */
	inline int32 FaceVert(const FMesh& Mesh, const std::vector<int32>* Faces, int32 LocalFace, int32 Corner)
	{
		return Mesh.F(Faces ? (*Faces)[LocalFace] : LocalFace, Corner);
	}

	/** Surface consensus for topological operations */
	struct FSurfaceCensus
	{
		/** Euler V - E + F */
		int32 Chi() const
		{
			return static_cast<int32>(Vertices.size()) - static_cast<int32>(EdgeFaceCount.size()) + NumFaces;
		}

		/** Dumb check if there's any boundary */
		bool AnyBoundary() const
		{
			for (const auto& [Edge, Count] : EdgeFaceCount)
			{
				if (Count == 1)
				{
					return true;
				}
			}
			
			return false;
		}
		
		/** All unique vertices */
		std::unordered_set<int32> Vertices;

		/** Number of faces on *undirected* edges */
		std::unordered_map<uint64, int32> EdgeFaceCount;
		
		/** Number of faces */
		int32 NumFaces = 0;
	};

	/** Census of a whole mesh */
	inline FSurfaceCensus BuildSurfaceCensus(const FMesh& Mesh)
	{
		FSurfaceCensus Census;
		Census.NumFaces = Mesh.NumFaces();
		
		for (int32 Tri = 0; Tri < Mesh.NumFaces(); Tri++)
		{
			// Build face counts
			for (int32 Corner = 0; Corner < 3; Corner++)
			{
				Census.EdgeFaceCount[PackUndirectedEdge(
					Mesh.F(Tri, Corner),
					Mesh.F(Tri, (Corner + 1) % 3)
				)]++;
			}
			
			// Add unique vertices
			Census.Vertices.insert(Mesh.F(Tri, 0));
			Census.Vertices.insert(Mesh.F(Tri, 1));
			Census.Vertices.insert(Mesh.F(Tri, 2));
		}
		
		return Census;
	}

	/** Census of a mesh sub-set */
	inline FSurfaceCensus BuildSurfaceCensus(const FMesh& Mesh, const std::vector<int32>* Faces, int32 NumLocal)
	{
		FSurfaceCensus Census;
		Census.NumFaces = NumLocal;
		
		for (int32 LocalFace = 0; LocalFace < NumLocal; ++LocalFace)
		{
			// Build face counts
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 A = FaceVert(Mesh, Faces, LocalFace, Corner);
				const int32 B = FaceVert(Mesh, Faces, LocalFace, (Corner + 1) % 3);
				Census.EdgeFaceCount[PackUndirectedEdge(A, B)]++;
			}
			
			// Add unique vertices
			Census.Vertices.insert(FaceVert(Mesh, Faces, LocalFace, 0));
			Census.Vertices.insert(FaceVert(Mesh, Faces, LocalFace, 1));
			Census.Vertices.insert(FaceVert(Mesh, Faces, LocalFace, 2));
		}
		
		return Census;
	}

	/** Compute the genus from a set of counts */
	inline int32 GenusOf(int32 NumVerts, int32 NumEdges, int32 NumFaces, int32 BoundaryLoops)
	{
		const int32 Chi = NumVerts - NumEdges + NumFaces;
		return (2 - Chi - BoundaryLoops) / 2;
	}

	/** Compute the genus from a surface consensus */
	inline int32 GenusOf(const FSurfaceCensus& Census)
	{
		return GenusOf(
			static_cast<int32>(Census.Vertices.size()),
			static_cast<int32>(Census.EdgeFaceCount.size()),
			Census.NumFaces,
			BoundaryLoopCount(Census.EdgeFaceCount)
		);
	}

	/** Compute the genus from a mesh */
	inline int32 GenusOf(const FMesh& Mesh)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(GenusOf);
		return GenusOf(BuildSurfaceCensus(Mesh));
	}

	/** Compute the undirected genus from a mesh */
	inline int32 UndirectedGenusOf(const FMesh& Mesh, bool* bOutManifold)
	{
		const FSurfaceCensus Census = BuildSurfaceCensus(Mesh);
		
		if (bOutManifold)
		{
			*bOutManifold = true;
			
			// Validate it's 2-manifold
			for (const auto& [Edge, FaceCount] : Census.EdgeFaceCount)
			{
				if (FaceCount > 2)
				{
					*bOutManifold = false;
					break;
				}
			}
		}
		
		return (2 * NumComponents(Mesh) - Census.Chi() - BoundaryLoopCount(Census.EdgeFaceCount)) / 2;
	}
}
