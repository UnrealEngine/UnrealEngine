// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Mesh/MeshQueries.h"

#include "HAL/Platform.h"

#include <array>
#include <cstddef>
#include <map>
#include <set>
#include <vector>

namespace JOULE
{
	struct FBuildContext;
	struct FMesh;
	struct FVizSink;

	static constexpr double GArrParamEps = 1e-9;
	static constexpr double GArrOnEdgeRelTol2 = 1e-16;
	static constexpr double GArrDegenerateNormal = 1e-30;
	static constexpr double GArrVertexSnapT = 1e-7;
	static constexpr double GArrInPlaneEps = 1e-12;
	static constexpr double GArrMergeBucketScale = 1e6;
	inline constexpr double GComplexDegenerateNormal = 1e-12;
	inline constexpr int32 GMaxLedgerClasses = 64;
	inline constexpr int32 GTightenEdgeBudget = 200000;
	inline constexpr int32 GTightenSourcesSmall = 150;
	inline constexpr int32 GTightenSourcesLarge = 60;
	inline constexpr int32 GTightenLogLimit = 8;
	inline constexpr uint64 GArrNodeHashSeed = 0x9E3779B97F4A7C15ull;

	struct FArrEdge
	{
		int32 A = -1;
		int32 B = -1;

		/** the voxel face this segment lies on (the curtain face if the route picks it) */
		FCutFace Face;

		/** source mesh triangle (energy weighting) */
		int32 Tri = -1;

		/** fine-lattice length (Dijkstra base cost; uniform scale of world length) */
		double Length = 0.0;
	};

	struct FNodeIncidence
	{
		std::vector<int32> Edges;
	};

	struct FSurfaceFaceGraph
	{
		/** node positions in fine-lattice (vox) coords */
		std::vector<Vec3> NodePos;

		/** node lies on a mesh-boundary edge (a route target) */
		std::vector<char> NodeOnBoundary;

		/**
		 * The ORIGINAL mesh edge the node lies on ({-1,-1} = triangle-interior, a voxel-edge crossing).
		 * The embed step splits that edge in BOTH incident triangles through one shared vertex, so the
		 * provenance -- not a geometric re-test -- is what rules out T-junctions.
		 */
		std::vector<FUEdge> NodeMeshEdge;

		/** Every arrangement segment, one per canonical node pair */
		std::vector<FArrEdge> Edges;

		/** node -> incident edge indices */
		std::vector<FNodeIncidence> Incident;
	};

	struct FComplexShadowData
	{
		/** canonical node: 0 = mesh vertex, 1 = edge crossing, 2 = tri interior */
		std::vector<int8> NodeKind;

		/** kind-0 node -> its mesh vertex, else -1 */
		std::vector<int32> NodeVert;

		/** kind-1 node -> the mesh edge in its identity key, else {-1,-1} */
		std::vector<FUEdge> NodeEdgeKey;

		/** mesh vertex -> canonical node (when the vertex is a complex node) */
		std::map<int32, int32> VertNode;

		/** (tri, node A, node B): segment registration per crossed triangle */
		std::vector<std::array<int32, 3>> TriSegs;
	};

	struct FComplexLedger
	{
		struct FGenerator
		{
			/** Tightened loop length in fine-lattice units */
			double Len = 0.0;

			/** The loop is a consistent closed chain of SEGMENTS only (arcs are structure, not knife material) */
			bool bCuttable = false;

			/** Arrangement edge indices of the loop (filled only when cuttable) */
			std::vector<int32> SegEdges;
		};

		/** AUDIT-1 passed (chi of the fine complex == chi of the mesh); the ledger is withheld otherwise */
		bool bAuditOk = false;

		/** Tree-cotree handle classes on the capped complex (2g of what the grid can represent) */
		int32 HandleClasses = 0;

		/** Tightened class representatives in greedy shortest-first order */
		std::vector<FGenerator> Tightened;

		static FComplexLedger Build(
			const FBuildContext& Ctx, const FMesh& Mesh, const FSurfaceFaceGraph& G,
			const FComplexShadowData& Shadow, const Vec3& PMin,
			double Scale, int32 Res, int32 LatDepth, const char* Tag, FVizSink* Sink);
	};

	struct FEdgeNode
	{
		double T = 0.0;
		int32 Node = -1;

		/** Lexicographic, matching the std::pair ordering this replaced (std::sort order) */
		friend bool operator<(const FEdgeNode& A, const FEdgeNode& B)
		{
			return A.T != B.T ? A.T < B.T : A.Node < B.Node;
		}
	};

	struct FPlanarEdge
	{
		int64 A = 0;
		int64 B = 0;

		/** Lexicographic, matching the std::pair ordering this replaced (map/set iteration order) */
		friend bool operator<(const FPlanarEdge& X, const FPlanarEdge& Y)
		{
			return X.A != Y.A ? X.A < Y.A : X.B < Y.B;
		}

		/** Both keys equal */
		friend bool operator==(const FPlanarEdge& X, const FPlanarEdge& Y)
		{
			return X.A == Y.A && X.B == Y.B;
		}
	};

	struct FEdgeNodeReg
	{
		FUEdge Edge;
		int32 Node = -1;

		/** Lexicographic, matching the std::pair ordering this replaced (set iteration order) */
		friend bool operator<(const FEdgeNodeReg& A, const FEdgeNodeReg& B)
		{
			return A.Edge == B.Edge ? A.Node < B.Node : A.Edge < B.Edge;
		}
	};

	struct FTriSeg
	{
		int32 NodeA = -1;
		int32 NodeB = -1;
	};

	struct FFaceUse
	{
		FPlanarEdge PEdge;
		int32 Subface = -1;
	};

	struct FLoopEvent
	{
		char Kind = 0;
		int32 Id = -1;
	};

	struct FCEdgeEnds
	{
		int32 A = -1;
		int32 B = -1;
	};

	struct FNodeStep
	{
		int32 Node = -1;
		int32 Edge = -1;
	};

	struct FComplexAuditCounts
	{
		int32 ChiFine   = 0;
		int32 ChiMesh   = 0;
		int32 NonDisk   = 0;
		int32 Defect    = 0;
		int32 MeshGenus = 0;
	};

	int32 FindRootOf(std::vector<int32>& Parents, int32 X);

	void EmitComplexVizEvent(const FSurfaceFaceGraph& G, const std::vector<FUEdge>& Arcs,
	                         const FComplexLedger& Ledger, const FComplexAuditCounts& Audit,
	                         const Vec3& PMin, double Scale, int32 Res, int32 LatDepth,
	                         const char* Tag, FVizSink* Snk);

	struct FArrNodeKeyHash
	{
		size_t operator()(const std::array<int64, 4>& Key) const
		{
			uint64 Hash = GArrNodeHashSeed;
			for (int64 Field : Key)
			{
				Hash ^= static_cast<uint64>(Field) + GArrNodeHashSeed + (Hash << 6) + (Hash >> 2);
			}

			return static_cast<size_t>(Hash);
		}
	};

	struct FArrSplit
	{
		/** Parameter along the plane chord, 0 and 1 at the triangle edges */
		double S;

		/** The crossing lies on a boundary edge */
		bool bBoundary;

		/** Mesh edge the crossing lies on, (-1, -1) for a crossing inside the triangle */
		FUEdge MeshEdge;

		/** Arrangement node key of the crossing */
		std::array<int64, 4> Key;

		/** Context token of the crossed edge */
		int64 CtxEdge;
	};

	FSurfaceFaceGraph BuildSurfaceFaceArrangement(
	const FBuildContext& Ctx, const FMesh& Mesh,
	const Vec3& PMin, double Scale, int32 Res,
	int32 LatDepth,
	FComplexShadowData* OutShadow = nullptr);

	struct FComplexBuildScratch
	{
		/** undirected mesh edge -> {tri0, tri1, use count} */
		std::map<FUEdge, std::array<int32, 3>> EdgeTris;

		std::vector<FBoundaryLoop> Loops;
		int32 MeshComps = 0;
		int32 MeshB     = 0;
		int32 MeshChi   = 0;
		int32 MeshGenus = 0;

		// Canonical node registry.
		std::map<FUEdge, std::vector<FEdgeNode>> NodeOnEdge;
		std::set<FUEdge> SegSeen;
		std::map<FPlanarEdge, FUEdge> SegPrOf;
		std::map<int32, std::vector<FTriSeg>> TriSegsOf;

		// Per-triangle planar subdivision.
		int32 SubfaceCount = 0;
		int32 DegenTris    = 0;
		int32 BadEulerTris = 0;

		/** subface union-find (regions) */
		std::vector<int32> RParent;

		/** {tri, ka, kb} -> subface */
		std::map<std::array<int64, 3>, int32> IntervalFace;

		/** (pedge, subface) per orbit edge */
		std::vector<FFaceUse> FaceUse;

		/** segment node pair -> flanking subfaces */
		std::map<FUEdge, std::vector<int32>> SegFlank;

		// Mesh-edge interval glue.
		int32 GlueCount  = 0;
		int32 LookupFail = 0;

		// Boundary arcs.
		std::vector<FUEdge> Arcs;

		/** arc -> visible-loop index (its hole face in the dual) */
		std::vector<int32> ArcLoop;

		/** arc -> flanking region root (the other dual side) */
		std::vector<int32> ArcRegion;

		/** lip-stretch segment -> visible-loop index */
		std::map<FUEdge, int32> LipHole;

		int32 VisLoops       = 0;
		int32 InvisibleLoops = 0;

		// Fine inventory and audits.
		std::map<int32, int32> RegionFaces;
		int32 RCount  = 0;
		int32 ChiFine = 0;
		FComplexAuditCounts Audit;

		// Tree-cotree ledger.
		int32 NodeCount  = 0;
		int32 SegCount   = 0;
		int32 CEdgeCount = 0;
		std::vector<double> CEdgeLen;
		std::map<int32, int32> RegIx;
		int32 NDual = 0;
		std::vector<int32> Generators;
		std::vector<int32> Cotree;
	};

	int64 VKey(int32 Vert);
	int64 NKey(int32 Node);

	FPlanarEdge SortedPEdge(int64 A, int64 B);

	void BuildMeshReference(const FMesh& Mesh, int32 NV, int32 NF, FComplexBuildScratch& S);

	void BuildNodeRegistry(const FMesh& Mesh, const FSurfaceFaceGraph& G,
	                       const FComplexShadowData& Shadow, const std::vector<Vec3>& Q,
	                       FComplexBuildScratch& S);

	void TracePlanarSubfaces(const FMesh& Mesh, const FSurfaceFaceGraph& G,
	                         const FComplexShadowData& Shadow, const std::vector<Vec3>& Q,
	                         int32 NF, FComplexBuildScratch& S);

	void GlueRegions(FComplexBuildScratch& S);

	void WalkBoundaryArcs(const FComplexShadowData& Shadow, FComplexBuildScratch& S);

	/** The complex viz event over the build's own state (fired from every ledger exit) */
	void EmitLedgerViz(const FSurfaceFaceGraph& G, const FComplexBuildScratch& S,
	                   const FComplexLedger& Ledger, const Vec3& PMin, double Scale,
	                   int32 Res, int32 LatDepth, const char* Tag, FVizSink* Sink);

	/** Fine inventory and the two audits */
	bool AuditComplex(const FSurfaceFaceGraph& G, FComplexBuildScratch& S, FComplexLedger& Ledger,
	                  const Vec3& PMin, double Scale, int32 Res, int32 LatDepth,
	                  const char* Tag, FVizSink* Sink);

	bool DualSides(const FSurfaceFaceGraph& G, FComplexBuildScratch& S, int32 Ei, int32& OutA,
	               int32& OutB);

	bool BuildTreeCotreeLedger(const FSurfaceFaceGraph& G, FComplexBuildScratch& S,
	                           FComplexLedger& Ledger, const Vec3& PMin, double Scale,
	                           int32 Res, int32 LatDepth, const char* Tag, FVizSink* Sink);

	struct FTightenTree
	{
		/** Shortest distance from the root per node */
		std::vector<double> Dist;

		/** Previous node on the shortest path per node */
		std::vector<int32> PrevNode;

		/** C-edge into each node on its shortest path */
		std::vector<int32> PrevEdge;

		/** Class annotation xor along the shortest path per node */
		std::vector<uint64> Pot;
	};

	struct FTightenClassBest
	{
		/** Loop length through the source */
		double Len = 0.0;

		/** Source node of the tree that found it */
		int32 Source = -1;

		/** Closing C-edge of the loop */
		int32 Edge = -1;
	};

	FCEdgeEnds TightenCEdgeEnds(const FSurfaceFaceGraph& G, const FComplexBuildScratch& S, int32 Ei);

	void BuildTightenTree(const std::vector<std::vector<FNodeStep>>& NodeAdj, const std::vector<double>& CEdgeLen,
	                      const std::vector<uint64>& Ann, int32 NodeCount, int32 Root, FTightenTree& Tree);

	std::map<uint64, FTightenClassBest> TightenBestFromSource(const FSurfaceFaceGraph& G, const FComplexBuildScratch& S,
	                                                           const std::vector<std::vector<FNodeStep>>& NodeAdj,
	                                                           const std::vector<uint64>& Ann, int32 Root);

	void TightenGenerators(const FSurfaceFaceGraph& G, FComplexBuildScratch& S,
	                       FComplexLedger& Ledger, const Vec3& PMin, double Scale,
	                       int32 Res, int32 LatDepth, const char* Tag, FVizSink* Sink);
}
