// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	struct FEdgeFaceSlot
	{
		friend bool operator<(const FEdgeFaceSlot& X, const FEdgeFaceSlot& Y)
		{
			return X.Edge != Y.Edge ? X.Edge < Y.Edge : X.Face < Y.Face;
		}

		friend bool operator==(const FEdgeFaceSlot& X, const FEdgeFaceSlot& Y)
		{
			return X.Edge == Y.Edge && X.Face == Y.Face;
		}

		/** Packed undirected edge */
		uint64 Edge = 0;

		/** Local face on the edge */
		int32 Face = -1;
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

		/** Index into Edges, -1 when absent */
		int32 EdgeIndex(uint64 Edge) const;

		/** Sorted packed undirected edges */
		std::vector<uint64> Edges;

		/** First incident face per edge */
		std::vector<int32> EdgeFaceStart;

		/** Local faces incident on each edge, back to back */
		std::vector<int32> EdgeFaces;

		/** First neighbour per vertex */
		std::vector<int32> AdjStart;

		/** Sorted neighbours of each vertex, back to back */
		std::vector<int32> Adj;

		/** Primal-tree parent of each vertex */
		std::vector<int32> VParent;

		/** Primal-tree depth of each vertex */
		std::vector<int32> VDepth;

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
