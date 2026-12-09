// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/CutWorkMesh.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/SeamWalk.h"
#include "JOULE/Optimizer.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <unordered_map>
#include <vector>

namespace JOULE
{
	inline constexpr double GCutEdgeDedupTol = 1e-6;
	inline constexpr double GCutAliasTol = 1e-7;
	inline constexpr double GCutCoincidentTol = 1e-9;
	inline constexpr double GCutEarAreaTol = 1e-12;
	inline constexpr double GCutEarContainTol = -1e-7;
	inline constexpr int32 GCutEarGuard = 10000;

	struct FEdgePoint
	{
		/** Packed undirected work-mesh edge */
		uint64 Edge = 0;

		/** Position along the edge from its lower to its higher vertex id */
		double Param = 0.0;

		/** The point */
		Vec3 Point = Vec3::Zero();

		/** Coarse segment whose walk placed it */
		int32 Segment = -1;

		/** Real vertex this point coincides with, or -1 */
		int32 Alias = -1;
	};

	struct FCutChord
	{
		/** Where the chord enters the triangle */
		FPathTag P;

		/** Where it leaves */
		FPathTag Q;

		/** Coarse segment it realizes */
		int32 Segment = -1;
	};

	struct FDupInfo
	{
		/** FEdgePoint id this vertex is a copy of, or -1 for every non-duplicate vertex */
		int32 Point = -1;

		/** 0 = left of the walked chord, 1 = right, -1 = undetermined (keyed by triangle instead) */
		int32 Side = -1;
	};

	struct FDupKey
	{
		friend bool operator<(const FDupKey& A, const FDupKey& B)
		{
			return A.Point != B.Point ? A.Point < B.Point : A.Side < B.Side;
		}

		/** FEdgePoint id */
		int32 Point = -1;

		/** Side of the chord, or the triangle when the side is undetermined */
		int32 Side = -1;
	};

	struct FPathRealEdge
	{
		/** Coarse segment it realizes */
		int32 Segment = -1;

		/** Start vertex in walk order */
		int32 From = -1;

		/** End vertex in walk order */
		int32 To = -1;
	};

	struct FSeamCutMesh
	{
		/** Vertex positions */
		std::vector<Vec3> Pos;

		/** Vertex provenance on the original fine vertices */
		std::vector<FVertexSource> Sources;

		/** Triangles */
		std::vector<std::array<int32, 3>> Faces;

		/** Original fine triangle each face descends from */
		std::vector<int32> FaceOrigin;

		/** Per vertex: the crossing point and side it duplicates, if any */
		std::vector<FDupInfo> DupOf;

		/** The merged crossing points */
		std::vector<FEdgePoint> EdgePoints;

		/** Chords that are existing real edges (zero-crossing, snapped, aliased, graph-routed); torn by the sector split, not the copy keying */
		std::map<FUEdge, FPathRealEdge> PathRealEdges;

		/** Real vertices the path runs through: seam vertices, snapped and aliased crossings */
		std::set<int32> PathRealVertices;

		/** Duplicates whose side could not be determined and were keyed by triangle instead */
		int32 NumSideFallbacks = 0;
	};

	struct FCutRetriangulator
	{
		FCutRetriangulator(const FCutWorkMesh& InWork, const std::vector<double>& InTriSense, FSeamCutMesh& InOut)
			: Work(InWork)
			, TriSense(InTriSense)
			, Out(InOut)
		{
		}

		Vec3 OrientedNormal(int32 Tri) const
		{
			return Work.Normal(Tri) * TriSense[Work.TriOrigin[Tri]];
		}

		Vec3 PosOf(const FPathTag& Tag) const
		{
			return Tag.IsVertex() ? Work.Pos[Tag.Vertex] : Out.EdgePoints[Tag.Crossing].Point;
		}

		void MergeCrossings(const std::vector<FRawCrossing>& Raw);

		FPathTag Resolve(const FPathTag& RawTag) const;

		static bool Contains(const std::vector<FPathTag>& Poly, const FPathTag& Tag)
		{
			return std::find(Poly.begin(), Poly.end(), Tag) != Poly.end();
		}

		void DedupeCoincident(std::vector<FPathTag>& Poly, std::vector<FCutChord>& Chords) const;

		void EarClip(const std::vector<FPathTag>& Poly, std::vector<std::array<FPathTag, 3>>& OutTris) const;

		void SplitAndTriangulate(const std::vector<FPathTag>& Poly, const std::vector<FCutChord>& Chords,
		                         std::vector<std::array<FPathTag, 3>>& OutTris) const;

		double ChordSide(const std::array<FPathTag, 3>& Sub, const FCutChord& Chord, int32 Tri) const;

		int32 Realize(const FPathTag& Tag, int32 Tri, const std::array<FPathTag, 3>& Sub, const std::vector<FCutChord>& Chords);

		void Run(const std::vector<FRawCrossing>& Raw, const std::unordered_map<int32, std::vector<FCutChord>>& ChordsPerTri);

		/** The walked mesh */
		const FCutWorkMesh& Work;

		/** Per ORIGINAL fine triangle, +1/-1: component winding relative to the coarse; chord sides are measured with the fine normal flipped by this */
		const std::vector<double>& TriSense;

		/** The cut mesh being built */
		FSeamCutMesh& Out;

		/** Packed edge -> its merged points, ordered from the lower to the higher vertex id */
		std::unordered_map<uint64, std::vector<int32>> PointsOnEdge;

		/** Raw crossing -> merged point */
		std::vector<int32> RawToPoint;

		/** (point, side) -> duplicate vertex */
		std::map<FDupKey, int32> DupIds;

		/** (point, triangle) -> duplicate vertex, for chords whose side could not be determined */
		std::map<FDupKey, int32> FallbackDupIds;
	};
}
