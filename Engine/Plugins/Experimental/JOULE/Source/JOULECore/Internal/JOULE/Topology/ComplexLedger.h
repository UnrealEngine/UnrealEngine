// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Mesh/MeshQueries.h"

#include "HAL/Platform.h"

#include <array>
#include <cstddef>
#include <iterator>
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

	struct FIndexSpan
	{
		const int32* begin() const { return First; }

		const int32* end() const { return Last; }

		/** First index */
		const int32* First = nullptr;

		/** One past the last index */
		const int32* Last = nullptr;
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

		FIndexSpan EdgesOf(int32 Node) const
		{
			return {IncidentEdges.data() + IncidentStart[Node], IncidentEdges.data() + IncidentStart[Node + 1]};
		}

		/** First incident edge per node */
		std::vector<int32> IncidentStart;

		/** Incident edge indices of every node, back to back */
		std::vector<int32> IncidentEdges;
	};

	struct FComplexShadowData
	{
		/** canonical node: 0 = mesh vertex, 1 = edge crossing, 2 = tri interior */
		std::vector<int8> NodeKind;

		/** kind-0 node -> its mesh vertex, else -1 */
		std::vector<int32> NodeVert;

		/** kind-1 node -> the mesh edge in its identity key, else {-1,-1} */
		std::vector<FUEdge> NodeEdgeKey;

		/** Canonical node -> mesh edges of the crossings merged into it */
		std::map<int32, std::vector<FUEdge>> NodeMergedEdges;

		/** Canonical node per mesh vertex */
		std::vector<int32> VertNode;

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

	struct FRegionEdge
	{
		friend bool operator<(const FRegionEdge& X, const FRegionEdge& Y)
		{
			return X.Region != Y.Region ? X.Region < Y.Region : X.PEdge < Y.PEdge;
		}

		friend bool operator==(const FRegionEdge& X, const FRegionEdge& Y)
		{
			return X.Region == Y.Region && X.PEdge == Y.PEdge;
		}

		/** Region root */
		int32 Region = -1;

		/** Fine edge */
		FPlanarEdge PEdge;
	};

	struct FRegionVert
	{
		friend bool operator<(const FRegionVert& X, const FRegionVert& Y)
		{
			return X.Region != Y.Region ? X.Region < Y.Region : X.Key < Y.Key;
		}

		friend bool operator==(const FRegionVert& X, const FRegionVert& Y)
		{
			return X.Region == Y.Region && X.Key == Y.Key;
		}

		/** Region root */
		int32 Region = -1;

		/** Fine vertex key */
		int64 Key = 0;
	};

	struct FGluePair
	{
		/** Subface on one side of the mesh edge */
		int32 A = -1;

		/** Subface on the other side */
		int32 B = -1;
	};

	struct FEdgeTriUse
	{
		/** Undirected mesh edge */
		FUEdge Edge;

		/** First two faces on the edge and the face count */
		std::array<int32, 3> Use = {-1, -1, 0};
	};

	struct FEdgeSlot
	{
		friend bool operator<(const FEdgeSlot& X, const FEdgeSlot& Y)
		{
			return X.Edge != Y.Edge ? X.Edge < Y.Edge : X.Slot < Y.Slot;
		}

		/** Packed undirected mesh edge */
		uint64 Edge = 0;

		/** Slot the edge came from */
		int32 Slot = -1;
	};

	struct FSegPrRecord
	{
		friend bool operator<(const FSegPrRecord& X, const FSegPrRecord& Y)
		{
			if (!(X.Sub == Y.Sub))
			{
				return X.Sub < Y.Sub;
			}

			return X.Tri != Y.Tri ? X.Tri < Y.Tri : X.Order < Y.Order;
		}

		/** Planar sub-edge */
		FPlanarEdge Sub;

		/** Segment node pair the sub-edge belongs to */
		FUEdge Seg;

		/** Triangle that registered it */
		int32 Tri = -1;

		/** Registration order within its triangle */
		int32 Order = 0;
	};

	struct FEdgeNodeEntry
	{
		friend bool operator<(const FEdgeNodeEntry& X, const FEdgeNodeEntry& Y)
		{
			return X.Edge != Y.Edge ? X.Edge < Y.Edge : X.Item < Y.Item;
		}

		/** Packed undirected mesh edge */
		uint64 Edge = 0;

		/** Node on the edge and its parameter */
		FEdgeNode Item;
	};

	struct FEdgeNodeKey
	{
		friend bool operator<(const FEdgeNodeKey& X, const FEdgeNodeKey& Y)
		{
			if (X.Edge != Y.Edge)
			{
				return X.Edge < Y.Edge;
			}

			return X.Node != Y.Node ? X.Node < Y.Node : X.Tri < Y.Tri;
		}

		/** Packed undirected mesh edge */
		uint64 Edge = 0;

		/** Node on the edge */
		int32 Node = -1;

		/** Proposal order */
		int32 Tri = -1;
	};

	struct FEdgeNodeSpan
	{
		const FEdgeNode* begin() const { return First; }

		const FEdgeNode* end() const { return Last; }

		std::reverse_iterator<const FEdgeNode*> rbegin() const { return std::reverse_iterator<const FEdgeNode*>(Last); }

		std::reverse_iterator<const FEdgeNode*> rend() const { return std::reverse_iterator<const FEdgeNode*>(First); }

		bool empty() const { return First == Last; }

		/** First node on the edge */
		const FEdgeNode* First = nullptr;

		/** One past the last node */
		const FEdgeNode* Last = nullptr;
	};

	struct FIntervalEntry
	{
		/** Fine edge of a subface */
		FPlanarEdge PEdge;

		/** Subface the edge bounds */
		int32 Subface = -1;
	};

	struct FFlankEntry
	{
		friend bool operator<(const FFlankEntry& X, const FFlankEntry& Y)
		{
			return X.Seg == Y.Seg ? X.Subface < Y.Subface : X.Seg < Y.Seg;
		}

		/** Segment node pair */
		FUEdge Seg;

		/** Subface flanking it */
		int32 Subface = -1;
	};

	struct FSegPrEntry
	{
		/** Sub-edge of a triangle side */
		FPlanarEdge Sub;

		/** Segment node pair the sub-edge belongs to */
		FUEdge Seg;
	};

	struct FTriSubfaces
	{
		/** Side sub-edges registered to a segment */
		std::vector<FSegPrEntry> SegPr;

		/** Orbit edges of every inner subface, back to back */
		std::vector<FPlanarEdge> OrbitEdges;

		/** End offset into OrbitEdges per inner subface */
		std::vector<int32> OrbitEnds;

		/** Degenerate triangle */
		bool bDegenerate = false;

		/** Planar Euler characteristic is not 2 */
		bool bBadEuler = false;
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

	struct FNodeAdjacency
	{
		/** First step per node */
		std::vector<int32> Start;

		/** Steps of every node, back to back */
		std::vector<FNodeStep> Steps;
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

	struct FArrOccurrence
	{
		friend bool operator<(const FArrOccurrence& X, const FArrOccurrence& Y)
		{
			return X.Key != Y.Key ? X.Key < Y.Key : X.Seq < Y.Seq;
		}

		/** Arrangement node key */
		std::array<int64, 4> Key = {0, 0, 0, 0};

		/** Segment end in registration order */
		int64 Seq = 0;
	};

	struct FArrKeyRun
	{
		friend bool operator<(const FArrKeyRun& X, const FArrKeyRun& Y)
		{
			return X.FirstSeq < Y.FirstSeq;
		}

		/** First segment end carrying the key */
		int64 FirstSeq = 0;

		/** First occurrence of the key in the sorted occurrences */
		int64 Begin = 0;

		/** One past the last occurrence */
		int64 End = 0;
	};

	struct FMergeBucketEntry
	{
		friend bool operator<(const FMergeBucketEntry& X, const FMergeBucketEntry& Y)
		{
			return X.Key != Y.Key ? X.Key < Y.Key : X.Node < Y.Node;
		}

		/** Rounded position bucket */
		std::array<int64, 3> Key = {0, 0, 0};

		/** Raw node id */
		int32 Node = -1;
	};

	struct FArrLocalSeg
	{
		/** Split at the segment start */
		FArrSplit SplitA;

		/** Split at the segment end */
		FArrSplit SplitB;

		/** Segment start in fine-lattice coords */
		Vec3 Y0;

		/** Segment end in fine-lattice coords */
		Vec3 Y1;

		/** Voxel face the segment lies on */
		FCutFace Face;
	};

	FSurfaceFaceGraph BuildSurfaceFaceArrangement(
	const FBuildContext& Ctx, const FMesh& Mesh,
	const Vec3& PMin, double Scale, int32 Res,
	int32 LatDepth,
	FComplexShadowData* OutShadow = nullptr);

	struct FComplexBuildScratch
	{
		/** undirected mesh edge -> {tri0, tri1, use count} */
		std::vector<FEdgeTriUse> EdgeTris;

		std::vector<FBoundaryLoop> Loops;
		int32 MeshComps = 0;
		int32 MeshB     = 0;
		int32 MeshChi   = 0;
		int32 MeshGenus = 0;

		// Canonical node registry.
		/** Mesh edges carrying nodes, packed and sorted */
		std::vector<uint64> NodeEdgeKeys;

		/** First node per carrying edge */
		std::vector<int32> NodeEdgeStart;

		/** Nodes of every carrying edge by parameter, back to back */
		std::vector<FEdgeNode> NodeEdgeItems;

		/** Arrangement segment node pairs, packed and sorted */
		std::vector<uint64> SegSeenKeys;

		/** Planar sub-edge -> segment */
		std::vector<FSegPrRecord> SegPrOf;

		/** Segments per triangle */
		std::vector<std::vector<FTriSeg>> TriSegsOf;

		// Per-triangle planar subdivision.
		int32 SubfaceCount = 0;
		int32 DegenTris    = 0;
		int32 BadEulerTris = 0;

		/** subface union-find (regions) */
		std::vector<int32> RParent;

		/** Fine edge -> subface per triangle */
		std::vector<FIntervalEntry> Intervals;

		/** First interval per triangle */
		std::vector<int32> IntervalStart;

		/** One past the last interval per triangle */
		std::vector<int32> IntervalEnd;

		/** (pedge, subface) per orbit edge */
		std::vector<FFaceUse> FaceUse;

		/** Segment node pair -> flanking subface */
		std::vector<FFlankEntry> SegFlanks;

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
		/** Region roots, ascending */
		std::vector<int32> RegionRoots;

		/** Region root per subface */
		std::vector<int32> RootOf;

		int32 RCount  = 0;
		int32 ChiFine = 0;
		FComplexAuditCounts Audit;

		// Tree-cotree ledger.
		int32 NodeCount  = 0;
		int32 SegCount   = 0;
		int32 CEdgeCount = 0;
		std::vector<double> CEdgeLen;

		/** Region index per region root */
		std::vector<int32> RegIxOfRoot;

		/** Dual face on one side per c-edge */
		std::vector<int32> DualA;

		/** Dual face on the other side per c-edge */
		std::vector<int32> DualB;

		/** The c-edge has two dual sides */
		std::vector<char> bDual;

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

	bool DualSides(const FSurfaceFaceGraph& G, const FComplexBuildScratch& S, int32 Ei, int32& OutA,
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

		/** C-edges of the loop through the source */
		std::vector<int32> Loop;
	};

	FCEdgeEnds TightenCEdgeEnds(const FSurfaceFaceGraph& G, const FComplexBuildScratch& S, int32 Ei);

	void BuildTightenTree(const FNodeAdjacency& NodeAdj, const std::vector<double>& CEdgeLen,
	                      const std::vector<uint64>& Ann, int32 NodeCount, int32 Root, FTightenTree& Tree);

	std::map<uint64, FTightenClassBest> TightenBestFromSource(const FSurfaceFaceGraph& G, const FComplexBuildScratch& S,
	                                                           const FNodeAdjacency& NodeAdj,
	                                                           const std::vector<uint64>& Ann, int32 Root);

	void TightenGenerators(const FSurfaceFaceGraph& G, FComplexBuildScratch& S,
	                       FComplexLedger& Ledger, const Vec3& PMin, double Scale,
	                       int32 Res, int32 LatDepth, const char* Tag, FVizSink* Sink);
}
