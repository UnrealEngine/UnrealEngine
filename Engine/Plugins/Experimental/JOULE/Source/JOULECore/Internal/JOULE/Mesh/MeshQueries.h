// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "HAL/Platform.h"

#include <array>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace JOULE
{
	struct FBoundaryLoop
	{
		std::vector<int32> Verts;
	};

	struct FSurfaceCensus
	{
		/** Euler V - E + F */
		int32 Chi() const
		{
			return static_cast<int32>(Vertices.size()) - static_cast<int32>(EdgeFaceCount.size()) + NumFaces;
		}

		/** Dumb check if there's any boundary */
		bool AnyBoundary() const;

		/** All unique vertices */
		std::unordered_set<int32> Vertices;

		/** Number of faces on *undirected* edges */
		std::unordered_map<uint64, int32> EdgeFaceCount;

		/** Number of faces */
		int32 NumFaces = 0;
	};

	std::unordered_map<uint64, int32> UndirectedEdgeCounts(const FMesh& Mesh);

	bool AnyBoundaryEdge(const FMesh& Mesh);

	/** Boundary components by flooding the boundary edges; OutLabel gets the component per boundary vertex */
	int32 BoundaryLoopCount(const std::unordered_map<uint64, int32>& EdgeFaceCount, std::map<int32, int32>* OutLabel = nullptr);

	int32 BoundaryLoopCount(const FMesh& Mesh);

	double RestBoundaryLen(const FMesh& Mesh);

	int32 NumComponents(const FMesh& Mesh);

	/** Boundary loops traced along Edge2Tri (cycle-guarded) */
	std::vector<FBoundaryLoop> BoundaryLoops(const FMesh& Mesh);

	/** Every vertex has at most one outgoing boundary half-edge */
	bool IsManifoldBoundary(const FMesh& Mesh);

	/** Rest-space endpoints of every edge with a single incident face */
	std::vector<std::array<Vec3, 2>> BoundaryEdgePositions(const FMesh& Mesh);

	/** Face corner of a whole mesh, or of the Faces subset when given */
	inline int32 FaceVert(const FMesh& Mesh, const std::vector<int32>* Faces, int32 LocalFace, int32 Corner)
	{
		return Mesh.F(Faces ? (*Faces)[LocalFace] : LocalFace, Corner);
	}

	FSurfaceCensus BuildSurfaceCensus(const FMesh& Mesh);

	FSurfaceCensus BuildSurfaceCensus(const FMesh& Mesh, const std::vector<int32>* Faces, int32 NumLocal);

	/** Genus from the counts of a single connected surface */
	inline int32 GenusOf(int32 NumVerts, int32 NumEdges, int32 NumFaces, int32 BoundaryLoops)
	{
		const int32 Chi = NumVerts - NumEdges + NumFaces;
		return (2 - Chi - BoundaryLoops) / 2;
	}

	int32 GenusOf(const FSurfaceCensus& Census);

	int32 GenusOf(const FMesh& Mesh);

	/** Genus over all components; bOutManifold reports whether every edge has at most two faces */
	int32 UndirectedGenusOf(const FMesh& Mesh, bool* bOutManifold);
}
