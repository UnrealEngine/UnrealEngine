// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace JOULE
{
	struct FMesh;

	struct FDualArc
	{
		/** Local face index on the far side */
		int32 Face;

		/** Packed undirected edge crossed */
		uint64 Edge;
	};

	struct FHomologyBasis
	{
		/** Build all immediate adjacency */
		void BuildAdjacency(const FMesh& Mesh, const std::vector<int32>* Faces, int32 NumLocal);

		/** Build all trees and their find generators */
		void BuildTreesAndGenerators(const FMesh& Mesh, const std::vector<int32>* Faces, int32 NumLocal);

		/** Get the tree for a given homology edge */
		std::vector<int32> ExtractTreeCycle(uint64 HomologyEdge);

		/** From a given cycle classify which "side" we're on */
		std::vector<int32> ClassifyCycleSides(
		const FMesh& Mesh, const std::vector<int32>* Faces, int32 NumLocal,
		    const std::vector<int32>& Cycle
		) const;

		/** Every undirected edge seen while building adjacency */
		std::unordered_set<uint64> AllEdges;

		/** Primal-tree parent of each vertex */
		std::unordered_map<int32, int32> VParent;

		/** Primal-tree depth of each vertex */
		std::unordered_map<int32, int32> VDepth;

		/** Association from an undirected edge to the local faces incident on it */
		std::unordered_map<uint64, std::vector<int32>>       EdgeToFace;

		/** Association from a vertex to its adjacent vertices */
		std::unordered_map<int32, std::unordered_set<int32>> VertAdj;

		/** Generators, edges which don't exist in any tree */
		std::vector<uint64> Homology;
	};

	/** Evaluate the genus count with a stencil separator */
	int32 GenusWithStencil(
	const FMesh& Mesh, const std::vector<int32>* Faces, int32 NumLocal,
	const std::vector<int32>& Cycle, const std::vector<int32>& Sides, int32 FirstDupId
	);

	struct FHandleCycle
	{
		std::vector<int32> Verts;
	};

	/** Find all loops that will reduce the genus count */
	std::vector<FHandleCycle> FindGenusReducingLoopsSorted(const FMesh& Mesh);
}
