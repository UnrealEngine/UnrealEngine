// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Reduce/Envelope.h"
#include "JOULECore/Internal/JOULE/Reduce/Quadric.h"
#include "HAL/Platform.h"

#include <vector>

namespace JOULE
{
	struct FFeatureAdjacency;
	struct FFeatureMesh;

	inline constexpr int64  GRegionMaxCellSpan = 4096;
	inline constexpr uint32 GRegionUnmarked    = ~0u;

	enum class ERegionPlacement : uint8
	{
		Anchor,
		Border,
		Quadric
	};

	struct FRegionWorkMesh
	{
		bool Alive(int32 Face) const
		{
			return !FDead[Face];
		}

		int32 Corner(int32 Face, int32 k) const
		{
			return Tri[3 * Face + k];
		}

		const Vec3& CornerPos(int32 Face, int32 k) const
		{
			return Pos[Tri[3 * Face + k]];
		}

		Vec3 FaceNormal(int32 Face) const
		{
			const Vec3& A = CornerPos(Face, 0);
			return (CornerPos(Face, 1) - A).cross(CornerPos(Face, 2) - A);
		}

		double FaceArea(int32 Face) const
		{
			return 0.5 * FaceNormal(Face).norm();
		}

		int32 NumFaces() const
		{
			return static_cast<int32>(Tri.size() / 3);
		}

		int32 NumVerts() const
		{
			return static_cast<int32>(Pos.size());
		}

		void Build(const FFeatureMesh& Fine, const FFeatureAdjacency& Adj, const std::vector<int32>& InLabel);

		void CompactVertexFaces(int32 Vert);

		void GatherFaces(int32 Vert, std::vector<int32>& Out) const;

		void RecountComponentFaces();

		/** Positions */
		std::vector<Vec3> Pos;

		/** Three vertex ids per face */
		std::vector<int32> Tri;

		/** Face no longer part of the surface */
		std::vector<uint8> FDead;

		/** Vertex still carries a live face */
		std::vector<uint8> VAlive;

		/** Vertex touches a boundary edge */
		std::vector<uint8> VBnd;

		/** Vertex -> first corner slot of its incidence list */
		std::vector<int32> VFHead;

		/** Corner slot -> next corner slot of the same vertex */
		std::vector<int32> VFNext;

		/** Component id per vertex */
		std::vector<int32> Component;

		/** Live faces per component */
		std::vector<int32> ComponentFaces;

		/** Per-vertex quadrics */
		std::vector<FQuadric> Quadrics;

		/** Bumped when a vertex's quadric changes */
		std::vector<uint32> Version;

		/** Per-attempt ring stamp */
		std::vector<uint32> Mark;

		/** Ring faces of Keep per ring vertex */
		std::vector<int32> CntA;

		/** Ring faces of Gone per ring vertex */
		std::vector<int32> CntB;

		/** Surviving faces per ring vertex */
		std::vector<int32> CntN;

		/** Region label per face */
		std::vector<int32> Label;

		/** Vertex is a region corner */
		std::vector<uint8> Anchor;
	};

	struct FRegionEnvelopeGrid
	{
		void Build(const std::vector<Vec3>& Verts, const std::vector<int32>& TriIdx, const Vec3& BLo, double CellEdge);

		bool Hit(const Vec3& Point, double Eps, double Pad, int32 Tri) const;

		bool Within(const Vec3& Point, double Eps, int32& LastHit) const;

		/** Grid origin */
		Vec3 Lo = Vec3::Zero();

		/** Cell edge */
		double Cell = 1.0;

		/** Cell key -> first entry */
		FLinearMap Start;

		/** Sorted cell key per entry */
		std::vector<uint64> Keys;

		/** Triangle per entry */
		std::vector<int32> Items;

		/** Triangles spanning too many cells */
		std::vector<int32> Always;

		/** Source vertices */
		const std::vector<Vec3>* VP = nullptr;

		/** Source triangles */
		const std::vector<int32>* TP = nullptr;

		/** Per-triangle box min */
		std::vector<Vec3> BoxLo;

		/** Per-triangle box max */
		std::vector<Vec3> BoxHi;
	};

	struct FRegionEnvelope
	{
		/** Grid over the source triangles */
		FRegionEnvelopeGrid Grid;

		/** Envelope radius */
		double Eps = 0.0;

		/** Source vertex positions */
		std::vector<Vec3> SourcePos;

		/** Source triangles */
		std::vector<int32> SourceTri;

		/** Face -> first certified source vertex */
		std::vector<int32> FaceHead;

		/** Source vertex -> next in its face's chain */
		std::vector<int32> PointNext;

		/** Per-face generation stamp for the widened search */
		std::vector<uint32> FaceMark;
	};

	struct FRegionCollapseRules
	{
		/** Two-sided envelope */
		FRegionEnvelope* Envelope = nullptr;

		/** A boundary collapse keeps the dropped vertex this close to the new chord */
		double BorderEps = 0.0;

		/** Min area of a rewritten triangle */
		double AreaFloor = 0.0;

		/** Min shortest edge of a rewritten triangle */
		double MinEdge = 0.0;

		/** Min old-vs-new normal agreement of a well-shaped moved face */
		double FlipDot = 0.0;

		/** Min shape quality of a rewritten triangle */
		double QualityFloor = 0.0;
	};

	struct FRegionCollapseEngine
	{
		FRegionCollapseEngine(FRegionWorkMesh& InMesh, const FRegionCollapseRules& InRules, uint32 GenBase)
			: Mesh(InMesh)
			, Rules(InRules)
			, Ledger(&InMesh.ComponentFaces)
			, CurGen(GenBase)
		{
		}

		void Touch(int32 Nbr);

		double EdgeCost(int32 A, int32 B) const;

		bool RegionsContained();

		bool GeometryOk(const Vec3& NewPos, int32 Keep, int32 Gone) const;

		bool WithinEnvelope(const Vec3& NewPos, int32 Keep, int32 Gone);

		void HoistCandidates(const std::vector<int32>& Faces, const Vec3& NewPos, int32 Keep, int32 Gone);

		int32 CertifyingFace(int32 Point, const std::vector<int32>& Faces) const;

		bool CertificatesHold(const Vec3& NewPos, int32 Keep, int32 Gone);

		bool PrepareCollapse(int32 Keep, int32 Gone);

		int32 TryCollapse(int32 Keep, int32 Gone);

		void Commit(const Vec3& NewPos, int32 Keep, int32 Gone);

		/** The mesh every op mutates */
		FRegionWorkMesh& Mesh;

		/** Acceptance tests */
		const FRegionCollapseRules& Rules;

		/** Parallel group this worker owns */
		int32 Group = -1;

		/** Vertices shared between groups */
		const std::vector<uint8>* Frontier = nullptr;

		/** Component face ledger this worker checks and commits against */
		std::vector<int32>* Ledger = nullptr;

		/** Generation counter for the ring stamps */
		uint32 CurGen = 0;

		/** This attempt's ring */
		std::vector<int32> Ring;

		/** Opposite vertices already probed */
		std::vector<int32> ProbedVerts;

		/** Live faces of Keep */
		std::vector<int32> FA;

		/** Live faces of Gone */
		std::vector<int32> FB;

		/** Faces on the collapsed edge */
		std::vector<int32> FacesAB;

		/** Faces rewritten by the collapse */
		std::vector<int32> SurvF;

		/** One-ring faces for the widened certificate search */
		std::vector<int32> WideF;

		/** Distinct regions around Keep */
		std::vector<int32> RegionsA;

		/** Duplicate-face detection keys */
		std::vector<uint64> PairKeys;

		/** Affected source points */
		std::vector<int32> AffPts;

		/** New certifying face per affected point */
		std::vector<int32> AffCert;

		/** Hoisted candidate corners */
		std::vector<Vec3> CandPos;

		/** Hoisted candidate box min */
		std::vector<Vec3> CandLo;

		/** Hoisted candidate box max */
		std::vector<Vec3> CandHi;

		/** Last source triangle that answered an envelope probe */
		int32 EnvLastHit = -1;
	};

	struct FRegionDecimateParams
	{
		/** Envelope radius in the mesh's own frame */
		double Eps = 0.001;

		/** Faces per parallel group */
		int32 FacesPerGroup = 8192;

		/** Input faces per output face the collapse budget aims at, 0 for envelope-only */
		double TargetFaceRatio = 0.0;

		/** Size the grid-pass groups by live faces instead of input faces */
		bool bLiveGroups = false;

		/** Shifted grid passes after the region pass */
		int32 NumGridPasses = 3;

		/** Log the per-pass lines */
		bool bVerbose = true;
	};

	struct FRegionDecimateTiming
	{
		/** Seconds building the work mesh, quadrics, envelope and anchors */
		double SetupSeconds = 0.0;

		/** Seconds in the parallel gated passes */
		double ParallelSeconds = 0.0;

		/** Seconds in the serial sweeps */
		double SerialSeconds = 0.0;

		/** Collapses in the parallel passes */
		int64 ParallelCollapses = 0;

		/** Total collapses */
		int64 NumCollapses = 0;

		/** Parallel groups of the region pass */
		int32 NumGroups = 0;

		/** Region corner vertices */
		int32 NumAnchors = 0;

		/** Vertices shared between groups in the region pass */
		int32 NumFrontier = 0;

		/** Serial sweeps run */
		int32 NumSweeps = 0;
	};

	void RegionDecimate(const FFeatureMesh& Fine,
	                    const FFeatureAdjacency& Adj,
	                    const std::vector<int32>& Label,
	                    int32 NumRegions,
	                    const FRegionDecimateParams& Params,
	                    FFeatureMesh& Out,
	                    FRegionDecimateTiming& Timing);
}
