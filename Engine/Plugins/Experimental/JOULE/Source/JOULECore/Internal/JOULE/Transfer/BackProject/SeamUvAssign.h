// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Field/FieldEvaluate.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <unordered_map>
#include <vector>

namespace JOULE
{
	struct FCoarseSeamGraph;
	struct FComponentMatch;
	struct FPathRealEdge;
	struct FSeamCutMesh;
	struct FSectorCopies;
	struct FTriBVH;

	inline constexpr int32 GSeamUvRestrictHops = 3;
	inline constexpr double GSeamUvRestrictSlack = 2.0;
	inline constexpr double GSeamUvHostableArea = 1e-12;
	inline constexpr double GSeamUvGoodAgreement = 0.5;
	inline constexpr double GSeamUvWeakAgreementPenalty = 10.0;
	inline constexpr double GSeamUvCascadeFrac = 0.5;
	inline constexpr int32 GSeamUvIncidentVoteWeight = 8;
	inline constexpr double GFieldTransferMaxDisplacement = 0.5;
	inline constexpr int32 GFieldTransferFaceSlots = 24;
	inline constexpr double GFieldTransferSheetBoxSlack = 0.5;

	enum class EFieldTransferGuard : uint8
	{
		Untouched,
		Displaced,
		NoPiece,
		NoLeaf,
		Undetermined,
		Sheet,
		Magnitude,
		Untangled
	};

	struct FFieldTransferSource
	{
		static bool HoldsSlot(const std::array<int32, GFieldTransferFaceSlots>& Slots, int32 Slot)
		{
			return Slot != INDEX_NONE && std::find(Slots.begin(), Slots.end(), Slot) != Slots.end();
		}

		bool SharesSheet(int32 Piece, int32 Leaf, int32 Face, const Vec3& HostA, const Vec3& HostB, const Vec3& HostC) const;

		/** Chart pieces with a solved field, placed into the coarse atlas */
		std::vector<FCarriedPiece> Pieces;

		/** Per piece, per corner slot: the leaves reading it */
		std::vector<std::vector<std::vector<int32>>> SlotLeaves;

		/** Per coarse face: the piece holding its three vertices */
		std::vector<int32> PieceOfFace;

		/** Per coarse face: the corner slots its three vertices read */
		std::vector<std::array<int32, GFieldTransferFaceSlots>> FaceSlots;

		/** Per coarse face: its longest uv edge */
		std::vector<double> FaceUvSize;
	};

	struct FCoarseSource
	{
		Vec3 Corner(int32 Face, int32 K) const
		{
			return Rest->row((*F)(Face, K)).transpose();
		}

		Vec2 UvAt(int32 Face, const Vec3& Bary) const
		{
			return Bary(0) * Uv->row((*F)(Face, 0)).transpose() + Bary(1) * Uv->row((*F)(Face, 1)).transpose()
			     + Bary(2) * Uv->row((*F)(Face, 2)).transpose();
		}

		double Project(const Vec3& P, int32 Face, Vec2& OutUv) const;

		/** Rest positions */
		const MatX* Rest = nullptr;

		/** Faces */
		const MatXi* F = nullptr;

		/** Solved UVs */
		const MatX* Uv = nullptr;
	};

	struct FSeamUvAssigner
	{
		FSeamUvAssigner(const FSeamCutMesh& InCut, const FSectorCopies& InCopies, const FCoarseSeamGraph& InSeams,
		                const FCoarseSource& InCoarse, const std::vector<double>& InTriSense,
		                const std::unordered_map<int32, int32>& InPositionOfPathVertex)
			: Cut(InCut)
			, Copies(InCopies)
			, Seams(InSeams)
			, Coarse(InCoarse)
			, TriSense(InTriSense)
			, PositionOfPathVertex(InPositionOfPathVertex)
		{
		}

		bool GlobalClosest(int32 Vert, int32& OutFace, Vec3& OutBary, double& OutDistSq) const;

		int32 SideFace(int32 Segment, int32 Side) const;

		void BuildAdjacency();

		void Dilate(int32 Seed, int32 Hops, std::vector<int32>& OutFaces) const;

		void AssignDuplicates();

		int32 RealEdgeSide(int32 V, int32 U, int32 Face, const FPathRealEdge& Edge) const;

		void AssignSeamCopies();

		double Agreement01(int32 Vert, int32 Face) const;

		static double HostScore(double Dist, double Agreement);

		void BestScoring(int32 Vert, const std::vector<int32>& Candidates, int32& OutFace, double& OutScore, double& OutDist, Vec2& OutUv) const;

		void ResolveRestricted(int32 Vert, const std::vector<int32>& Layer, int32 CurrentLayer, std::vector<int32>& Scratch);

		void EvaluateDisplacement(int32 Vert);

		void AssignOriginals(const FTriBVH& CoarseBvh);

		void Run(const FTriBVH& InCoarseBvh);

		/** The side-keyed cut mesh */
		const FSeamCutMesh& Cut;

		/** Its sector copies */
		const FSectorCopies& Copies;

		/** The coarse seam graph the cut realizes */
		const FCoarseSeamGraph& Seams;

		/** The coarse mesh the UVs come from */
		const FCoarseSource& Coarse;

		/** Per ORIGINAL fine triangle, +1/-1: component winding relative to the coarse, indexed through FSeamCutMesh::FaceOrigin */
		const std::vector<double>& TriSense;

		/** Fine path vertex -> coarse position id, -1 for snapped/aliased real vertices */
		const std::unordered_map<int32, int32>& PositionOfPathVertex;

		/** Per cut vertex: its UV */
		std::vector<Vec2> Uv;

		/** Per cut vertex: the coarse face it read from, or -1 */
		std::vector<int32> Host;

		/** Per cut vertex: whether it has a UV */
		std::vector<char> bResolved;

		/** Per cut vertex: the solved field's uv minus its linear uv */
		std::vector<Vec2> Displacement;

		/** Per cut vertex: what its displacement is */
		std::vector<EFieldTransferGuard> Guard;

		/** Vertex -> start of its neighbours in NeighborData */
		std::vector<int32> NeighborStart;

		/** Neighbour vertices, per vertex sorted and -1-padded */
		std::vector<int32> NeighborData;

		/** Vertex -> start of its faces in VertFaceData */
		std::vector<int32> VertFaceStart;

		/** Incident faces, grouped by vertex */
		std::vector<int32> VertFaceData;

		/** Coarse face -> the face across each of its edges, -1 on a boundary or non-manifold edge */
		std::vector<std::array<int32, 3>> CoarseAcross;

		/** Area-weighted fine vertex normals in the coarse's orientation sense (TriSense applied) */
		std::vector<Vec3> VertexNormal;

		/** Unnormalized coarse face normals */
		std::vector<Vec3> CoarseFaceNormal;

		/** Per coarse face: whether it has UV area to host anything */
		std::vector<char> bCoarseFaceHostable;

		/** Per coarse face: its longest edge */
		std::vector<double> CoarseFaceSize;

		/** Vertices adjacent to a resolved seam-band vertex: side settled by connectivity, no distance override */
		std::vector<char> bSeamNeighbour;

		/** The coarse BVH, set by Run */
		const FTriBVH* CoarseBvh = nullptr;

		/** When set, global queries for a vertex use the coarse faces of its own fine component's match */
		const FComponentMatch* Components = nullptr;

		/** When set, hosted originals take the solved field's uv */
		const FFieldTransferSource* Field = nullptr;
	};
}
