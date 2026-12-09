// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <Eigen/Dense>
#include <Eigen/IterativeLinearSolvers>

#include <map>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace JOULE
{
	struct FTriBVH;

	static constexpr int32 GDilationKeyBits = 19;
	static constexpr int32 GDilationDepthShift = 3 * GDilationKeyBits;
	static constexpr int32 GDilationPositionBits = 20;
	static constexpr int32 GDilationCorners = 8;
	static constexpr int32 GDilationFaces = 6;
	static constexpr int32 GDilationFaceCorners = 4;
	static constexpr int32 GDilationNone = -1;
	static constexpr int32 GDilationVacant = -1;
	static constexpr int32 GDilationQueued = -2;
	static constexpr int32 GDilationSplit = -3;
	static constexpr int32 GDilationRankPinned = 0;
	static constexpr int32 GDilationRankDerived = 1;
	static constexpr int32 GDilationRankFree = 2;
	static constexpr int32 GDilationFaceNoParent = 0;
	static constexpr int32 GDilationFaceAccepted = 1;
	static constexpr int32 GDilationFaceCut = 2;
	static constexpr int32 GDilationFaceUnrelated = 4;
	static constexpr double GDilationSolveTolerance = 1e-12;
	static constexpr int32 GDilationSolveMaxIterations = 20000;
	static constexpr double GDilationSheetTolerance = 0.1;
	static constexpr int32 GDilationSheetProbeMax = 16;
	static constexpr double GDilationSideFloor = 0.05;
	static constexpr double GDilationSideSpread = 4.0;
	static constexpr double GDilationSideSeed = 0.1;
	static constexpr double GDilationSideReachCells = 1.0;
	static constexpr double GDilationSplitReachCells = 2.0;
	static constexpr int32 GDilationSplitPasses = 4;
	static constexpr int32 GDilationSlotSource = 0;
	static constexpr int32 GDilationSlotFilled = 1;
	static constexpr int32 GDilationSlotSurface = 2;
	static constexpr int32 GDilationSlotInherited = 3;
	static constexpr int32 GDilationSlotDerived = 4;
	static constexpr int32 GDilationSlotHarmonic = 5;
	static constexpr double GDilationMsPerSecond = 1000.0;
	static constexpr int32 GDilationSourceLeaf = 8;
	static constexpr int32 GDilationSourceStackMax = 64;
	static constexpr int32 GDilationCoarsenCells = 1;

	struct FDilationSettings
	{
		/** How far off the occupied region the field must resolve, in root box units */
		double Distance = 0.0;

		/** Side of the root box, in the units of Distance */
		double RootSize = 1.0;

		/** UV distance under which two pinned corners at one position are one corner; a few material cache texels */
		double AgreeUV = 0.01;

		/** Whether undetermined source corners are filled from the surface when nothing is grown */
		bool bFillUndetermined = true;
	};

	struct FDilationField
	{
		/** Subdivision depth per leaf */
		VecXi LeafDepth;

		/** Integer cell coordinate at that leaf's depth, rows = leaves, cols = 3 */
		MatXi LeafI;

		/** Corner slot indices, rows = leaves, cols = 8 */
		MatXi LeafCorner;

		/** Corner values, rows = slots, cols = 2 */
		MatX CornerValues;

		/** Min corner of the root box in the surface's space; with RootSize it places every corner */
		Vec3 Origin = Vec3::Zero();

		/** Doublings of the lattice root this frame carries, the lattice root centred inside */
		int32 RootShift = 0;

		/** Per leaf, the leaf it was fitted from: itself, or for a grown leaf the nearest of its parents'; empty is identity */
		std::vector<int32> LeafSource;

		/** Per slot, whether the solver determined its value; an undetermined slot is an unknown of the fill; empty is all */
		std::vector<char> SlotDetermined;

		/** Per leaf, the cells between it and the sources across faces, zero for a source; empty is all sources */
		VecXi LeafRing;

		/** Per slot, where its value came from: one of the GDilationSlot kinds; empty is all source */
		std::vector<int32> SlotKind;

		/** Surface vertex positions in the field's space, rows = vertices, cols = 3; the pull's nearest-point source */
		MatX SurfaceV;

		/** Surface uvs, rows = vertices, cols = 2 */
		MatX SurfaceUv;

		/** Surface triangles, rows = triangles, cols = 3 */
		MatXi SurfaceF;

		/** Parent faces refused because their corners disagreed with what the cell already held */
		int32 RefusedCut = 0;

		/** Parent faces refused because they shared no root with what the cell already held */
		int32 RefusedUnrelated = 0;

		/** Source slots the solver left undetermined, taken as unknowns */
		int32 Undetermined = 0;

		/** Free corner roots pinned to the uv of the nearest surface point on their sheet */
		int32 PullTargets = 0;

		/** Free corner roots before the pull; those it left take the harmonic fill */
		int32 Unknowns = 0;

		/** Uv sheets of the surface: its components through shared vertices */
		int32 Sheets = 0;

		/** Grown cells that held a corner of the other side of a slit and were given their own */
		int32 SplitCells = 0;

		/** Corners those cells were given, pinned on their side */
		int32 SplitCorners = 0;

		/** Conjugate gradient iterations over every solve */
		int32 SolveIterations = 0;

		/** Milliseconds marking the region */
		double MarkMs = 0.0;

		/** Milliseconds growing the rings */
		double GrowMs = 0.0;

		/** Milliseconds in the Dirichlet solve */
		double SolveMs = 0.0;

		/** Milliseconds choosing targets and pulling */
		double PullMs = 0.0;
	};

	double DilationCellSize(double RootSize, int32 Depth);

	int32 DilationRadiusAtDepth(const FDilationSettings& Settings, int32 Depth);

	int64 DilationKey(int32 Depth, int32 X, int32 Y, int32 Z);

	int64 DilationPositionKey(int32 X, int32 Y, int32 Z);

	void DilationCornerOffset(int32 Corner, int32& OutX, int32& OutY, int32& OutZ);

	int32 DilationAxisBit(int32 Axis);

	void DilationFace(int32 Face, int32& OutAxis, int32& OutSign);

	struct FDilationCell
	{
		/** Subdivision depth the cell lives at */
		int32 Depth = 0;

		/** Cell coordinate at that depth */
		int32 X = 0;

		/** Cell coordinate at that depth */
		int32 Y = 0;

		/** Cell coordinate at that depth */
		int32 Z = 0;

		/** Face-adjacency distance from the occupied region in finest cell units, zero for sources */
		int32 Ring = 0;

		/** Cells between this one and the sources across faces, zero for a source and one for a cell touching one */
		int32 RingIndex = 0;

		/** Source leaf this cell is, or the nearest leaf among its parents' */
		int32 Leaf = GDilationNone;

		/** Dof per corner, GDilationNone until assigned */
		int32 Dof[GDilationCorners] = {
			GDilationNone, GDilationNone, GDilationNone, GDilationNone,
			GDilationNone, GDilationNone, GDilationNone, GDilationNone
		};
	};

	struct FDilationCoord
	{
		/** Subdivision depth */
		int32 Depth = 0;

		/** Cell coordinate at that depth */
		int32 X = 0;

		/** Cell coordinate at that depth */
		int32 Y = 0;

		/** Cell coordinate at that depth */
		int32 Z = 0;
	};

	int32 DilationCoordAxis(const FDilationCoord& Coord, int32 Axis);

	void DilationBlockRange(const FDilationCoord& Node, int32 Shift, int32 Margin, int32* OutLo, int32* OutHi);

	struct FDilationCoordAxisLess
	{
		bool operator()(const FDilationCoord& A, const FDilationCoord& B) const
		{
			return DilationCoordAxis(A, Axis) < DilationCoordAxis(B, Axis);
		}

		/** Axis compared */
		int32 Axis = 0;
	};

	struct FDilationSourceNode
	{
		/** Lowest cell coordinate among the node's sources, per axis */
		int32 Min[3] = { 0, 0, 0 };

		/** Highest cell coordinate among the node's sources, per axis */
		int32 Max[3] = { 0, 0, 0 };

		/** First source of the node */
		int32 Start = 0;

		/** Sources in the node, zero on an interior node */
		int32 Count = 0;

		/** Left child */
		int32 Left = GDilationNone;

		/** Right child */
		int32 Right = GDilationNone;
	};

	struct FDilationSourceTree
	{
		void Build(const std::vector<FDilationCoord>& InSources);

		int32 BuildNode(int32 Start, int32 Count);

		bool AnyWithin(const int32* Lo, const int32* Hi) const;

		/** Source cells of one depth, reordered by the build */
		std::vector<FDilationCoord> Sources;

		/** The tree, node 0 the root */
		std::vector<FDilationSourceNode> Nodes;
	};

	struct FDilationTerm
	{
		/** Dof the term reads, or the unknown index while assembling */
		int32 Dof = GDilationNone;

		/** Weight the term carries */
		double Weight = 0.0;

		/** Corner of the donor cell the term reads, so the term can follow the cell's corners when they change */
		int32 Corner = GDilationNone;
	};

	struct FDilationDerived
	{
		/** First term in the shared term list */
		int32 First = 0;

		/** Number of terms */
		int32 Count = 0;

		/** Cell whose face the corner hangs on */
		int32 Cell = GDilationNone;
	};

	struct FDilationEdge
	{
		/** Lower root of the edge */
		int32 A = GDilationNone;

		/** Higher root of the edge */
		int32 C = GDilationNone;

		/** Conductance, the edge length in finest cell units */
		double Weight = 1.0;
	};

	/** Vec2 is fixed size vectorizable, so its containers carry the aligned allocator like Mat38Vec does */
	using FDilationValues = std::vector<Vec2, Eigen::aligned_allocator<Vec2>>;

	struct FDilationBuilder
	{
		int32 Size(int32 Depth) const
		{
			return 1 << (MaxDepth - Depth);
		}

		int32 AddDof(const Vec2& Value, int32 Rank, int32 Ring);

		int32 Find(int32 Dof);

		bool Outranks(int32 A, int32 B) const;

		bool Union(int32 A, int32 B);

		int32 CellRoot(int32 Cell, int32 Corner)
		{
			return Find(Cells[Cell].Dof[Corner]);
		}

		Vec2 Evaluate(int32 Dof);

		void CornerPosition(const FDilationCell& C, int32 Corner, int32& OutX, int32& OutY, int32& OutZ) const;

		bool Occupied(int32 Depth, int32 X, int32 Y, int32 Z) const;

		bool AncestorOccupied(int32 Depth, int32 X, int32 Y, int32 Z) const;

		int32 CellContaining(int32 Fx, int32 Fy, int32 Fz) const;

		int32 PlaceCell(const FDilationCell& Cell);

		void AddSources();

		void FuseCoincidentPinned();

		void MarkSite(const FDilationCoord& Node);

		void MarkDescend(int32 Depth, int32 Radius, const FDilationSourceTree& Tree, const FDilationCoord& Node);

		void MarkRegion();

		int32 NeighbourAcross(const FDilationCell& C, int32 Face, int32 Corner, int32& OutPx, int32& OutPy, int32& OutPz) const;

		bool SameTerms(int32 Dof, const FDilationTerm* Candidate, int32 Count);

		bool EquivalentDerived(int32 A, int32 B);

		int32 DonationAt(int32 Neighbour, int32 Px, int32 Py, int32 Pz);

		bool Connected(int32 A, int32 B);

		void GroupNeighbours(const int32* Neighbour, int32 Count, int32* OutGroup);

		int32 InheritFace(int32 Cell, int32 Face, int32 Ring, bool& bHasParent, int32& OutParent);

		double LeafDistance2(int32 Leaf, double Cx, double Cy, double Cz) const;

		Vec2 EvalLeafClamped(int32 Leaf, int32 Px, int32 Py, int32 Pz) const
		{
			return EvalLeafAt(Leaf, Vec3(Px, Py, Pz));
		}

		Vec2 EvalLeafAt(int32 Leaf, const Vec3& Fine) const;

		void AdoptHanging(int32 Cell, int32 Face, int32 Ring);

		bool CoupleFace(int32 Cell, int32 Face, int32 Ring);

		bool HasOlderNeighbour(const FDilationCell& Cell, int32 Ring) const;

		void CollectFinerAcross(const FDilationCoord& Node, int32 Depth, int32 Face, std::vector<int32>& OutCells) const;

		void FinerCellsAcross(int32 Depth, int32 X, int32 Y, int32 Z, int32 Face, std::vector<int32>& OutCells) const;

		bool FinerSourceAcross(int32 Depth, int32 X, int32 Y, int32 Z);

		void InheritFaces(int32 Cell, int32 Ring, int32* OutStatus, int32* OutParent);

		void ChooseLineage(int32 Cell, const int32* Parent);

		void IndexRing(int32 Cell, const int32* Parent);

		void SeedFreshCorners(int32 Cell, int32 Ring);

		void PlaceCandidate(int32 Depth, int32 X, int32 Y, int32 Z, int32 Ring, bool bSplit, std::vector<int32>& RingCells);

		void EnqueueBelow(const FDilationCoord& Site, int32 Face, int32 Ring, std::map<int32, std::vector<FDilationCoord>>& Pending);

		void Enqueue(int32 Cell, std::map<int32, std::vector<FDilationCoord>>& Pending);

		void Grow();

		void CollectUnknown(int32 Dof);

		void AppendForm(int32 Dof, double Scale, std::vector<FDilationTerm>& Form, Vec2& Constant);

		Vec2 FootUv(int32 Tri, const Vec3& Bary) const;

		Vec3 FootPosition(int32 Tri, const Vec3& Bary) const;

		static int32 SheetRoot(std::vector<int32>& Parent, int32 Vert);

		void BuildSheets();

		bool FootOnSheet(const Vec3& P, int32 Sheet, int32& OutTri, Vec3& OutBary) const;

		bool TriangleNearUv(int32 Tri, const Vec2& Guess, double Tolerance) const;

		bool FootOnSide(const Vec3& P, int32 Sheet, const Vec2& Guess, double Tolerance, double Reach, int32& OutTri, Vec3& OutBary) const;

		bool CellSideGuess(int32 Cell, Vec2& OutGuess, double& OutTolerance);

		double LeafGap(int32 Leaf, int32 Tri, const Vec3& Bary) const;

		bool FootNearLeaf(int32 Leaf, int32 Tri, const Vec3& Bary) const;

		void AssignLeafSheets();

		int32 CellSheet(int32 Cell) const;

		void PinToSurface();

		Vec2 EvalCellAt(int32 Cell, const Vec3& Fine);

		void SplitMixedCells();

		void RefreshDerived();

		void CollectEdges(std::vector<FDilationEdge>& OutEdges);

		void AssembleDirichlet(const std::vector<FDilationEdge>& Edges, std::vector<Trip>& OutTriplets, MatX& OutRhs);

		bool RunSolver(const std::vector<Trip>& Triplets, const MatX& Rhs, MatX& InOutGuess);

		void Solve();

		int32 SlotKindOf(int32 Dof);

		FDilationField Emit();

		/** The field being grown */
		const FDilationField* In = nullptr;

		/** Closest-point tree over the field's surface */
		const FTriBVH* Bvh = nullptr;

		/** Growth settings */
		FDilationSettings Settings;

		/** Finest leaf depth; positions are measured in cells of it */
		int32 MaxDepth = 0;

		/** Corner slots of the source field */
		int32 SourceSlots = 0;

		/** Source leaves, before any growth */
		int32 SourceCells = 0;

		/** Cells the rings added past the sources */
		int32 GrownCells = 0;

		/** Source cells first, then the grown rings */
		std::vector<FDilationCell> Cells;

		/** DilationKey -> cell index, or GDilationVacant / GDilationQueued / GDilationSplit for a marked site nothing stands on */
		std::unordered_map<int64, int32> Sites;

		/** DilationKey of every strict ancestor of an occupied cell */
		std::unordered_set<int64> Interior;

		/** DilationKey of every strict ancestor of a marked site */
		std::unordered_set<int64> MarkedBelow;

		/** Occupied cells finer than a face's cell across it, reused between faces */
		std::vector<int32> AcrossScratch;

		/** DilationPositionKey -> pinned dofs at that position */
		std::unordered_map<int64, std::vector<int32>> PinnedAt;

		/** DilationPositionKey -> derived dofs at that position */
		std::unordered_map<int64, std::vector<int32>> DerivedAt;

		/** Per derived dof: its term range */
		std::vector<FDilationDerived> Derived;

		/** Terms of every derived dof, back to back */
		std::vector<FDilationTerm> Terms;

		/** Values per dof; the first SourceSlots are the original slots, in their own order */
		FDilationValues DofValue;

		/** Per dof: GDilationRankPinned, GDilationRankDerived or GDilationRankFree */
		std::vector<int32> DofRank;

		/** Per dof: the ring it was created in, zero for sources */
		std::vector<int32> DofRing;

		/** Union-find over dofs; a root is the most authoritative member, then the oldest, then the lowest */
		std::vector<int32> DofParent;

		/** Per dof: index into Derived, or GDilationNone */
		std::vector<int32> DofDerived;

		/** Per dof: the uv sheet its cell stands on, or GDilationNone for any */
		std::vector<int32> DofSheet;

		/** Per dof: whether the pull pinned it to the surface */
		std::vector<char> DofTargeted;

		/** Per surface triangle: its uv sheet */
		std::vector<int32> TriSheet;

		/** Per source leaf: the sheet its field reproduces, or GDilationNone when one sheet is all there is */
		std::vector<int32> LeafSheet;

		/** Uv sheets of the surface */
		int32 SheetCount = 0;

		/** Per dof: unknown index in the solve, or GDilationNone */
		std::vector<int32> Unknown;

		/** Root dof per unknown */
		std::vector<int32> UnknownDof;

		/** Free corner roots before the pull */
		int32 Unknowns = 0;

		/** Parent faces refused because their corners disagreed with what the cell already held */
		int32 RefusedCut = 0;

		/** Parent faces refused because they shared no root with what the cell already held */
		int32 RefusedUnrelated = 0;

		/** Free corner roots pinned to the uv of the nearest surface point on their sheet */
		int32 PullTargets = 0;

		/** Grown cells that held a corner of the other side of a slit */
		int32 SplitCells = 0;

		/** Corners such cells were given of their own, pinned on their side */
		int32 SplitCorners = 0;

		/** Whether the solve converged; values stay at their seeds otherwise */
		bool bSolved = false;

		/** Iterations the solve took */
		int32 SolveIterations = 0;

		/** Milliseconds in the Dirichlet solve */
		double SolveMs = 0.0;

		/** Milliseconds choosing targets and pulling */
		double PullMs = 0.0;
	};

	FDilationField DilateField(const FDilationField& In, const FDilationSettings& Settings);
}
