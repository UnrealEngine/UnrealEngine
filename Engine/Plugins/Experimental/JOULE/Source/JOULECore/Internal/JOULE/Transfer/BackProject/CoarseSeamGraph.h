// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "HAL/Platform.h"

#include <array>
#include <map>
#include <vector>

namespace JOULE
{
	inline constexpr double GSeamPositionQuantum = 1e-5;
	inline constexpr double GSeamUvDifferTol = 1e-3;
	inline constexpr double GSeamHairlineEdgeFrac = 0.5;
	inline constexpr double GSeamHairlineRelTol = 2e-4;
	inline constexpr double GSeamTJunctionRelTol = 0.05;
	inline constexpr double GSeamTJunctionAbsTol = 1e-4;
	inline constexpr double GSeamChainPairRelTol = 1.0;

	struct FSeamBoundaryEdge
	{
		/** Start position in the face's winding order */
		int32 PosFrom = -1;

		/** End position in the face's winding order */
		int32 PosTo = -1;

		/** The one face on the edge */
		int32 Face = -1;
	};

	struct FSeamSegment
	{
		/** Lower position id */
		int32 PosA = -1;

		/** Higher position id */
		int32 PosB = -1;

		/** Face whose winding traverses PosA -> PosB */
		int32 FaceLeft = -1;

		/** Face whose winding traverses PosB -> PosA */
		int32 FaceRight = -1;

		/** Fine piece the tear lies on */
		int32 FinePiece = -1;
	};

	struct FSeamEdgeCopy
	{
		/** Vertex at the lower position */
		int32 VertA = -1;

		/** Vertex at the higher position */
		int32 VertB = -1;

		/** UV of VertA */
		Vec2 UvA = Vec2::Zero();

		/** UV of VertB */
		Vec2 UvB = Vec2::Zero();
	};

	struct FCoarseSeamGraph
	{
		int32 Degree(int32 Pos) const
		{
			return static_cast<int32>(SegmentsAt[Pos].size());
		}

		bool IsSeamPosition(int32 Pos) const
		{
			return !SegmentsAt[Pos].empty();
		}

		int32 PieceOfFace(int32 Face) const
		{
			return FinePieceOfFace.empty() || Face < 0 ? -1 : FinePieceOfFace[Face];
		}

		bool FacesShareAPiece(int32 FaceA, int32 FaceB) const
		{
			return PieceOfFace(FaceA) < 0 || PieceOfFace(FaceB) < 0 || PieceOfFace(FaceA) == PieceOfFace(FaceB);
		}

		bool IsOpenTip(int32 Pos) const
		{
			return Degree(Pos) == 1 && VertsAt[Pos].size() >= 2 && PositionUvSpread[Pos] > GSeamUvDifferTol;
		}

		int32 AddExtension(int32 TipPos, const Vec3& BoundaryPoint);

		static int32 VertexAtPosition(const MatXi& F, const std::vector<int32>& PositionOf, int32 Face, int32 Pos);

		void Build(
			const MatX& Rest,
			const MatXi& F,
			const MatX& Uv,
			const std::vector<std::array<Vec3, 2>>* SourceBoundary = nullptr,
			const std::vector<int32>* FinePieceOfVert = nullptr);

		void PairTJunctions(const std::map<FUEdge, std::vector<FSeamEdgeCopy>>& Copies,
		                    const std::map<FUEdge, int32>& FacesOnVidEdge,
		                    const std::map<FUEdge, FSeamBoundaryEdge>& DirectedVidEdge);

		void PairChains(const std::vector<FSeamBoundaryEdge>& Unmatched, std::vector<char>& OutConsumed);

		/** Coarse face -> fine piece */
		std::vector<int32> FinePieceOfFace;

		/** Coarse vertex -> position id (dense, every coarse vertex) */
		std::vector<int32> PositionOf;

		/** Position id -> rest position */
		std::vector<Vec3> Positions;

		/** Position id -> coarse vertices there */
		std::vector<std::vector<int32>> VertsAt;

		/** Position id -> largest UV distance between the coarse copies there (0 for a single copy) */
		std::vector<double> PositionUvSpread;

		/** The torn edges, as position pairs with their side faces */
		std::vector<FSeamSegment> Segments;

		/** (PosA, PosB) -> segment index */
		std::map<FUEdge, int32> SegmentOfPositions;

		/** Position id -> incident segments (empty off the seam) */
		std::vector<std::vector<int32>> SegmentsAt;

		/** Segments that did not end up with exactly one left and one right face */
		int32 NumSideAnomalies = 0;

		/** Segments recovered from tears whose two sides carry different vertex chains */
		int32 NumTJunctionSegments = 0;

		/** Boundary lip edges with no coincident twin (single-copy), before chain pairing */
		int32 NumUnmatchedLipEdges = 0;

		/** Unmatched lip chains found between two anchors */
		int32 NumChains = 0;

		/** Anchor pairs whose chains could not be paired */
		int32 NumChainPairsRejected = 0;

		/** Detected lip pairs that were already boundary edges of the source (see Build's SourceBoundary) */
		int32 NumSourceBoundarySegments = 0;
	};
}
