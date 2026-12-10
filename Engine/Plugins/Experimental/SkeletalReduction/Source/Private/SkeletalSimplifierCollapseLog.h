// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"

namespace SkeletalSimplifier
{
	/**
	* Optional record of the edge collapses performed by IMeshSimplifier::SimplifyMesh, in the order they happened.
	*
	* Replaying the log lets data the simplifier does not carry itself (e.g. morph target deltas) be transferred
	* from the source vertices onto the simplified mesh. All vertex indices refer to the vertex buffer the
	* simplifier was constructed with.
	*/
	struct FCollapseLog
	{
		/**
		* Two simplifier vertices that were given the same position and attributes by a collapse.
		* One side is INDEX_NONE for a vertex that is not on an edge of the collapsed group, but is coincident with
		* an end of one. It was moved to the collapsed position and its attributes were fitted to that position
		* from its own triangles alone. Like every vertex of the collapse, it took the bones of the end of the
		* representative edge nearest to the collapsed position.
		*/
		struct FVertexPair
		{
			int32 Vertex0Index = INDEX_NONE;
			int32 Vertex1Index = INDEX_NONE;
		};

		/** A single collapse of a group of coincident edges. */
		struct FEdgeCollapse
		{
			/** Range in VertexPairs holding every vertex affected by this collapse. */
			int32 FirstVertexPairIndex = 0;
			int32 NumVertexPairs = 0;

			/** Ends of the representative edge. Vertices coincident with either end are in VertexPairs. */
			int32 Vertex0Index = INDEX_NONE;
			int32 Vertex1Index = INDEX_NONE;

			/**
			* Where the collapsed position lies along the edge, as its projection onto the segment from
			* Vertex0 to Vertex1: 0 is at Vertex0, 1 is at Vertex1.
			*/
			float Alpha = 0.5f;
		};

		TArray<FEdgeCollapse> EdgeCollapses;
		TArray<FVertexPair> VertexPairs;

		void Reset()
		{
			EdgeCollapses.Reset();
			VertexPairs.Reset();
		}
	};
}
