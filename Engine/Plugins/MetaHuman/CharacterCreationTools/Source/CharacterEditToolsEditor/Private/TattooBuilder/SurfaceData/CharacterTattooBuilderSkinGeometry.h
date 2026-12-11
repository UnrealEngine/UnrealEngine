// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

class UCharacterTattooBuilderSurfaceData;

namespace UE::CharacterEditToolsEditor::Tattoo
{
	/** What FinalizeSkinGeometry found (logs, tests; the build report keeps the persistent counts). */
	struct FCharacterTattooBuilderSkinGeometryStats
	{
		int32 WeldedVertices = 0;
		/** Welded edges used by exactly two triangles (Adjacency entries / 2). */
		int32 SharedEdges = 0;
		/** Welded edges used by more than two triangles (their triangles are ambiguous). */
		int32 NonManifoldEdges = 0;
		/** Triangles with |cross| ^ 2 < 1e-20 are flagged as ambiguous. */
		int32 ZeroAreaTriangles = 0;
		int32 AmbiguousTriangles = 0;
		int32 Components = 0;
	};

	/**
	 * The derived part of the surface geometry build, on InOutData's Positions, Normals, UV0s, RenderVertexIndices, Indices,
	 * TriangleIds, LOD and MaterialSection: welded adjacency (round(p * 1e4)) with the
	 * AdjacencyCorners packing of the surface data header, ambiguous flags (degenerate welded edge, non-manifold edge, zero area),
	 * component ids, sorted boundary edges and the topology, geometry, and mesh-source revisions (InMeshPath feeds the latter).
	 * Split from FCharacterTattooBuilderSurfaceGeometryBuilder::Build so the construction rules are testable on synthetic data.
	 * False with OutError when the input arrays are empty or inconsistent.
	 */
	bool FinalizeSkinGeometry(TNotNull<UCharacterTattooBuilderSurfaceData*> InOutData, const FString& InMeshPath, FCharacterTattooBuilderSkinGeometryStats& OutStats, FText& OutError);
}
