// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Transfer/TriBVH.h"
#include "HAL/Platform.h"
#include "HAL/PlatformTime.h"

#include <Eigen/Dense>
#include <Eigen/IterativeLinearSolvers>

#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace JOULE
{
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

	inline double DilationCellSize(double RootSize, int32 Depth)
	{
		return RootSize / static_cast<double>(static_cast<int64>(1) << Depth);
	}

	inline int32 DilationRadiusAtDepth(const FDilationSettings& Settings, int32 Depth)
	{
		if (Settings.Distance <= 0.0 || Settings.RootSize <= 0.0)
		{
			return 0;
		}

		return static_cast<int32>(std::ceil(Settings.Distance / DilationCellSize(Settings.RootSize, Depth)));
	}

	inline int64 DilationKey(int32 Depth, int32 X, int32 Y, int32 Z)
	{
		const int64 Mask = (static_cast<int64>(1) << GDilationKeyBits) - 1;

		return (static_cast<int64>(X) & Mask)
			| ((static_cast<int64>(Y) & Mask) << GDilationKeyBits)
			| ((static_cast<int64>(Z) & Mask) << (2 * GDilationKeyBits))
			| (static_cast<int64>(Depth) << GDilationDepthShift);
	}

	inline int64 DilationPositionKey(int32 X, int32 Y, int32 Z)
	{
		const int64 Mask = (static_cast<int64>(1) << GDilationPositionBits) - 1;

		return (static_cast<int64>(X) & Mask)
			| ((static_cast<int64>(Y) & Mask) << GDilationPositionBits)
			| ((static_cast<int64>(Z) & Mask) << (2 * GDilationPositionBits));
	}

	inline void DilationCornerOffset(int32 Corner, int32& OutX, int32& OutY, int32& OutZ)
	{
		OutX = (Corner >> 2) & 1;
		OutY = (Corner >> 1) & 1;
		OutZ = Corner & 1;
	}

	inline int32 DilationAxisBit(int32 Axis)
	{
		return 4 >> Axis;
	}

	inline void DilationFace(int32 Face, int32& OutAxis, int32& OutSign)
	{
		OutAxis = (Face < 3) ? 2 - Face : Face - 3;
		OutSign = (Face < 3) ? -1 : 1;
	}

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

	inline int32 DilationCoordAxis(const FDilationCoord& Coord, int32 Axis)
	{
		switch (Axis)
		{
		case 0:
			return Coord.X;
		case 1:
			return Coord.Y;
		default:
			return Coord.Z;
		}
	}

	inline void DilationBlockRange(const FDilationCoord& Node, int32 Shift, int32 Margin, int32* OutLo, int32* OutHi)
	{
		const int32 Coord[3] = { Node.X, Node.Y, Node.Z };
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			OutLo[Axis] = (Coord[Axis] << Shift) - Margin;
			OutHi[Axis] = ((Coord[Axis] + 1) << Shift) - 1 + Margin;
		}
	}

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
		void Build(const std::vector<FDilationCoord>& InSources)
		{
			Sources = InSources;
			Nodes.clear();
			if (!Sources.empty())
			{
				BuildNode(0, static_cast<int32>(Sources.size()));
			}
		}

		int32 BuildNode(int32 Start, int32 Count)
		{
			const int32 Index = static_cast<int32>(Nodes.size());
			Nodes.push_back(FDilationSourceNode());

			FDilationSourceNode Node;
			Node.Start = Start;
			Node.Count = Count;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				Node.Min[Axis] = DilationCoordAxis(Sources[Start], Axis);
				Node.Max[Axis] = Node.Min[Axis];
			}
			for (int32 i = Start + 1; i < Start + Count; ++i)
			{
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					Node.Min[Axis] = std::min(Node.Min[Axis], DilationCoordAxis(Sources[i], Axis));
					Node.Max[Axis] = std::max(Node.Max[Axis], DilationCoordAxis(Sources[i], Axis));
				}
			}

			// Split the longest side at its median
			int32 Longest = 0;
			for (int32 Axis = 1; Axis < 3; ++Axis)
			{
				if (Node.Max[Axis] - Node.Min[Axis] > Node.Max[Longest] - Node.Min[Longest])
				{
					Longest = Axis;
				}
			}
			if (Count > GDilationSourceLeaf && Node.Max[Longest] > Node.Min[Longest])
			{
				const int32 Mid = Start + Count / 2;
				FDilationCoordAxisLess Less;
				Less.Axis = Longest;
				std::nth_element(Sources.begin() + Start, Sources.begin() + Mid, Sources.begin() + Start + Count, Less);

				Node.Left = BuildNode(Start, Mid - Start);
				Node.Right = BuildNode(Mid, Start + Count - Mid);
				Node.Count = 0;
			}

			Nodes[Index] = Node;

			return Index;
		}

		bool AnyWithin(const int32* Lo, const int32* Hi) const
		{
			if (Nodes.empty())
			{
				return false;
			}

			int32 Stack[GDilationSourceStackMax];
			int32 Top = 0;
			Stack[Top++] = 0;

			while (Top > 0)
			{
				--Top;
				const FDilationSourceNode& Node = Nodes[Stack[Top]];

				bool bApart = false;
				bool bInside = true;
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					bApart = bApart || Node.Max[Axis] < Lo[Axis] || Node.Min[Axis] > Hi[Axis];
					bInside = bInside && Node.Min[Axis] >= Lo[Axis] && Node.Max[Axis] <= Hi[Axis];
				}
				if (bApart)
				{
					continue;
				}
				if (bInside)
				{
					return true;
				}

				if (Node.Count > 0)
				{
					for (int32 i = Node.Start; i < Node.Start + Node.Count; ++i)
					{
						if (Sources[i].X >= Lo[0] && Sources[i].X <= Hi[0] && Sources[i].Y >= Lo[1] && Sources[i].Y <= Hi[1] && Sources[i].Z >= Lo[2] && Sources[i].Z <= Hi[2])
						{
							return true;
						}
					}
				}
				else if (Top + 2 <= GDilationSourceStackMax)
				{
					Stack[Top++] = Node.Left;
					Stack[Top++] = Node.Right;
				}
			}

			return false;
		}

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

		int32 AddDof(const Vec2& Value, int32 Rank, int32 Ring)
		{
			const int32 Dof = static_cast<int32>(DofValue.size());

			DofValue.push_back(Value);
			DofRank.push_back(Rank);
			DofRing.push_back(Ring);
			DofParent.push_back(Dof);
			DofDerived.push_back(GDilationNone);
			DofSheet.push_back(GDilationNone);
			DofTargeted.push_back(0);

			return Dof;
		}

		int32 Find(int32 Dof)
		{
			while (DofParent[Dof] != Dof)
			{
				DofParent[Dof] = DofParent[DofParent[Dof]];
				Dof = DofParent[Dof];
			}

			return Dof;
		}

		bool Outranks(int32 A, int32 B) const
		{
			if (DofRank[A] != DofRank[B])
			{
				return DofRank[A] < DofRank[B];
			}

			if (DofRing[A] != DofRing[B])
			{
				return DofRing[A] < DofRing[B];
			}

			return A < B;
		}

		bool Union(int32 A, int32 B)
		{
			A = Find(A);
			B = Find(B);

			if (A == B)
			{
				return false;
			}

			// A pinned slot outranks a derived corner outranks a free one, then the older class keeps the
			// root: a class's value comes from its most authoritative member and its ring is its root's
			if (Outranks(A, B))
			{
				DofParent[B] = A;
			}
			else
			{
				DofParent[A] = B;
			}

			return true;
		}

		int32 CellRoot(int32 Cell, int32 Corner)
		{
			return Find(Cells[Cell].Dof[Corner]);
		}

		Vec2 Evaluate(int32 Dof)
		{
			const int32 Root = Find(Dof);
			if (DofRank[Root] != GDilationRankDerived)
			{
				return DofValue[Root];
			}

			const FDilationDerived& Entry = Derived[DofDerived[Root]];
			Vec2 Out = Vec2::Zero();
			for (int32 i = 0; i < Entry.Count; ++i)
			{
				Out += Terms[Entry.First + i].Weight * Evaluate(Terms[Entry.First + i].Dof);
			}

			return Out;
		}

		void CornerPosition(const FDilationCell& C, int32 Corner, int32& OutX, int32& OutY, int32& OutZ) const
		{
			int32 Cx = 0;
			int32 Cy = 0;
			int32 Cz = 0;
			DilationCornerOffset(Corner, Cx, Cy, Cz);

			const int32 Shift = MaxDepth - C.Depth;
			OutX = (C.X + Cx) << Shift;
			OutY = (C.Y + Cy) << Shift;
			OutZ = (C.Z + Cz) << Shift;
		}

		bool Occupied(int32 Depth, int32 X, int32 Y, int32 Z) const
		{
			const auto It = Sites.find(DilationKey(Depth, X, Y, Z));

			return It != Sites.end() && It->second >= 0;
		}

		bool AncestorOccupied(int32 Depth, int32 X, int32 Y, int32 Z) const
		{
			for (int32 Up = 1; Up <= Depth; ++Up)
			{
				if (Occupied(Depth - Up, X >> Up, Y >> Up, Z >> Up))
				{
					return true;
				}
			}

			return false;
		}

		int32 CellContaining(int32 Fx, int32 Fy, int32 Fz) const
		{
			const int32 GridSize = 1 << MaxDepth;
			if (Fx < 0 || Fy < 0 || Fz < 0 || Fx >= GridSize || Fy >= GridSize || Fz >= GridSize)
			{
				return GDilationNone;
			}

			for (int32 Depth = MaxDepth; Depth >= 0; --Depth)
			{
				const int32 Shift = MaxDepth - Depth;
				const auto It = Sites.find(DilationKey(Depth, Fx >> Shift, Fy >> Shift, Fz >> Shift));
				if (It != Sites.end() && It->second >= 0)
				{
					return It->second;
				}
			}

			return GDilationNone;
		}

		int32 PlaceCell(const FDilationCell& Cell)
		{
			const int32 Index = static_cast<int32>(Cells.size());

			Cells.push_back(Cell);
			Sites[DilationKey(Cell.Depth, Cell.X, Cell.Y, Cell.Z)] = Index;

			for (int32 Up = 1; Up <= Cell.Depth; ++Up)
			{
				Interior.insert(DilationKey(Cell.Depth - Up, Cell.X >> Up, Cell.Y >> Up, Cell.Z >> Up));
			}

			return Index;
		}

		void AddSources()
		{
			const int32 LeafCount = static_cast<int32>(In->LeafDepth.size());

			for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
			{
				FDilationCell Cell;
				Cell.Depth = In->LeafDepth(Leaf);
				Cell.X = In->LeafI(Leaf, 0);
				Cell.Y = In->LeafI(Leaf, 1);
				Cell.Z = In->LeafI(Leaf, 2);
				Cell.Leaf = Leaf;

				for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
				{
					Cell.Dof[Corner] = In->LeafCorner(Leaf, Corner);
				}

				PlaceCell(Cell);
			}

			SourceCells = static_cast<int32>(Cells.size());
		}

		void FuseCoincidentPinned()
		{
			const double Agree2 = Settings.AgreeUV * Settings.AgreeUV;

			for (int32 Cell = 0; Cell < SourceCells; ++Cell)
			{
				for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
				{
					int32 Px = 0;
					int32 Py = 0;
					int32 Pz = 0;
					CornerPosition(Cells[Cell], Corner, Px, Py, Pz);

					std::vector<int32>& Here = PinnedAt[DilationPositionKey(Px, Py, Pz)];
					if (std::find(Here.begin(), Here.end(), Cells[Cell].Dof[Corner]) == Here.end())
					{
						Here.push_back(Cells[Cell].Dof[Corner]);
					}
				}
			}

			for (const auto& Entry : PinnedAt)
			{
				const std::vector<int32>& Here = Entry.second;

				for (size_t i = 0; i + 1 < Here.size(); ++i)
				{
					for (size_t j = i + 1; j < Here.size(); ++j)
					{
						if ((DofValue[Here[i]] - DofValue[Here[j]]).squaredNorm() <= Agree2)
						{
							Union(Here[i], Here[j]);
						}
					}
				}
			}
		}

		void MarkSite(const FDilationCoord& Node)
		{
			Sites.emplace(DilationKey(Node.Depth, Node.X, Node.Y, Node.Z), GDilationVacant);

			for (int32 Up = 1; Up <= Node.Depth; ++Up)
			{
				MarkedBelow.insert(DilationKey(Node.Depth - Up, Node.X >> Up, Node.Y >> Up, Node.Z >> Up));
			}
		}

		void MarkDescend(int32 Depth, int32 Radius, const FDilationSourceTree& Tree, const FDilationCoord& Node)
		{
			// Claimed already, by a source or an earlier depth?
			const int64 Key = DilationKey(Node.Depth, Node.X, Node.Y, Node.Z);
			if (Sites.find(Key) != Sites.end())
			{
				return;
			}

			// Beyond the Chebyshev radius of every source of the depth?
			const int32 Shift = Depth - Node.Depth;
			int32 Lo[3];
			int32 Hi[3];
			DilationBlockRange(Node, Shift, Radius, Lo, Hi);
			if (!Tree.AnyWithin(Lo, Hi))
			{
				return;
			}

			// Beyond the distance? A node holding a source of the depth holds surface
			DilationBlockRange(Node, Shift, 0, Lo, Hi);
			const double CellSize = DilationCellSize(Settings.RootSize, Node.Depth);
			const Vec3 Min = In->Origin + Vec3(Node.X, Node.Y, Node.Z) * CellSize;
			if (!Tree.AnyWithin(Lo, Hi) && !Bvh->BoxWithin(Min, Min + Vec3(CellSize, CellSize, CellSize), Settings.Distance))
			{
				return;
			}

			// The shell stands at the sources' own depth beside them and coarsens with the distance: a node is the
			// grown cell once no source of the depth lies nearer than its own side, unless an earlier depth marked
			// something inside it
			DilationBlockRange(Node, Shift, GDilationCoarsenCells * (1 << Shift) - 1, Lo, Hi);
			if (Node.Depth == Depth || (MarkedBelow.find(Key) == MarkedBelow.end() && !Tree.AnyWithin(Lo, Hi)))
			{
				MarkSite(Node);
				return;
			}

			for (int32 Child = 0; Child < GDilationCorners; ++Child)
			{
				int32 Cx = 0;
				int32 Cy = 0;
				int32 Cz = 0;
				DilationCornerOffset(Child, Cx, Cy, Cz);

				FDilationCoord Next;
				Next.Depth = Node.Depth + 1;
				Next.X = 2 * Node.X + Cx;
				Next.Y = 2 * Node.Y + Cy;
				Next.Z = 2 * Node.Z + Cz;
				MarkDescend(Depth, Radius, Tree, Next);
			}
		}

		void MarkRegion()
		{
			std::vector<FDilationCoord> Sources;
			FDilationSourceTree Tree;

			// Coarse first: a depth only claims what no coarser depth reaches, so the grown region takes the
			// coarsest depth that covers it and a fine leaf inside a coarse neighbourhood grows no fine shell.
			// Each depth descends the octree from the root, dropping a node once it is claimed, beyond the
			// Chebyshev radius of every source of the depth, or beyond the distance of the surface, so only the
			// cells the region can hold are ever visited; what survives is marked at the coarsest depth the
			// distance from the sources allows
			for (int32 Depth = 0; Depth <= MaxDepth; ++Depth)
			{
				const int32 Radius = DilationRadiusAtDepth(Settings, Depth);
				if (Radius <= 0)
				{
					continue;
				}

				Sources.clear();
				for (int32 Cell = 0; Cell < SourceCells; ++Cell)
				{
					if (Cells[Cell].Depth == Depth)
					{
						FDilationCoord Source;
						Source.Depth = Depth;
						Source.X = Cells[Cell].X;
						Source.Y = Cells[Cell].Y;
						Source.Z = Cells[Cell].Z;
						Sources.push_back(Source);
					}
				}
				if (Sources.empty())
				{
					continue;
				}

				Tree.Build(Sources);
				MarkDescend(Depth, Radius, Tree, FDilationCoord());
			}
		}

		int32 NeighbourAcross(const FDilationCell& C, int32 Face, int32 Corner, int32& OutPx, int32& OutPy, int32& OutPz) const
		{
			CornerPosition(C, Corner, OutPx, OutPy, OutPz);

			int32 Axis = 0;
			int32 Sign = 0;
			DilationFace(Face, Axis, Sign);

			int32 Q[3] = { OutPx, OutPy, OutPz };
			for (int32 a = 0; a < 3; ++a)
			{
				const bool bMax = (Corner & DilationAxisBit(a)) != 0;
				if (a == Axis)
				{
					Q[a] += Sign > 0 ? 0 : -1;
				}
				else if (bMax)
				{
					Q[a] -= 1;
				}
			}

			return CellContaining(Q[0], Q[1], Q[2]);
		}

		bool SameTerms(int32 Dof, const FDilationTerm* Candidate, int32 Count)
		{
			const FDilationDerived& Entry = Derived[DofDerived[Dof]];
			if (Entry.Count != Count)
			{
				return false;
			}

			// Terms were recorded as roots at creation and unions move roots, so compare through Find
			for (int32 i = 0; i < Count; ++i)
			{
				if (Find(Terms[Entry.First + i].Dof) != Find(Candidate[i].Dof) || Terms[Entry.First + i].Weight != Candidate[i].Weight)
				{
					return false;
				}
			}

			return true;
		}

		bool EquivalentDerived(int32 A, int32 B)
		{
			if (DofRank[A] != GDilationRankDerived || DofRank[B] != GDilationRankDerived)
			{
				return false;
			}

			const FDilationDerived& Entry = Derived[DofDerived[B]];

			return SameTerms(A, &Terms[Entry.First], Entry.Count);
		}

		int32 DonationAt(int32 Neighbour, int32 Px, int32 Py, int32 Pz)
		{
			const FDilationCell& N = Cells[Neighbour];
			const int32 Shift = MaxDepth - N.Depth;
			const int32 NSize = 1 << Shift;

			const int32 Rx = Px - (N.X << Shift);
			const int32 Ry = Py - (N.Y << Shift);
			const int32 Rz = Pz - (N.Z << Shift);

			const bool bCornerX = Rx == 0 || Rx == NSize;
			const bool bCornerY = Ry == 0 || Ry == NSize;
			const bool bCornerZ = Rz == 0 || Rz == NSize;
			if (bCornerX && bCornerY && bCornerZ)
			{
				return CellRoot(Neighbour, (Rx ? 4 : 0) + (Ry ? 2 : 0) + (Rz ? 1 : 0));
			}

			// A hanging position: the neighbour's face interpolates it, so the corner is a weighted read of
			// the neighbour's corners rather than a dof of its own
			const double Tx = static_cast<double>(Rx) / NSize;
			const double Ty = static_cast<double>(Ry) / NSize;
			const double Tz = static_cast<double>(Rz) / NSize;

			FDilationTerm Candidate[GDilationCorners];
			int32 Count = 0;
			bool bAllPinned = true;
			Vec2 Value = Vec2::Zero();

			for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
			{
				int32 Cx = 0;
				int32 Cy = 0;
				int32 Cz = 0;
				DilationCornerOffset(Corner, Cx, Cy, Cz);

				const double Wx = Cx ? Tx : 1.0 - Tx;
				const double Wy = Cy ? Ty : 1.0 - Ty;
				const double Wz = Cz ? Tz : 1.0 - Tz;
				const double Weight = Wx * Wy * Wz;
				if (Weight == 0.0)
				{
					continue;
				}

				const int32 Root = CellRoot(Neighbour, Corner);
				Candidate[Count].Dof = Root;
				Candidate[Count].Weight = Weight;
				Candidate[Count].Corner = Corner;
				++Count;

				bAllPinned = bAllPinned && DofRank[Root] == GDilationRankPinned;
				Value += Weight * Evaluate(Root);
			}

			const int64 PositionKey = DilationPositionKey(Px, Py, Pz);
			const double Agree2 = Settings.AgreeUV * Settings.AgreeUV;

			if (bAllPinned)
			{
				std::vector<int32>& Here = PinnedAt[PositionKey];
				for (const int32 Dof : Here)
				{
					if ((DofValue[Dof] - Value).squaredNorm() <= Agree2)
					{
						return Find(Dof);
					}
				}

				const int32 Dof = AddDof(Value, GDilationRankPinned, 0);
				Here.push_back(Dof);

				return Dof;
			}

			std::vector<int32>& Here = DerivedAt[PositionKey];
			for (const int32 Dof : Here)
			{
				if (SameTerms(Dof, Candidate, Count))
				{
					return Dof;
				}
			}

			const int32 Dof = AddDof(Value, GDilationRankDerived, N.Ring);
			FDilationDerived Entry;
			Entry.First = static_cast<int32>(Terms.size());
			Entry.Count = Count;
			Entry.Cell = Neighbour;

			DofDerived[Dof] = static_cast<int32>(Derived.size());
			Derived.push_back(Entry);
			Terms.insert(Terms.end(), Candidate, Candidate + Count);
			Here.push_back(Dof);

			return Dof;
		}

		bool Connected(int32 A, int32 B)
		{
			for (int32 i = 0; i < GDilationCorners; ++i)
			{
				const int32 Root = CellRoot(A, i);
				for (int32 j = 0; j < GDilationCorners; ++j)
				{
					if (CellRoot(B, j) == Root)
					{
						return true;
					}
				}
			}

			return false;
		}

		void GroupNeighbours(const int32* Neighbour, int32 Count, int32* OutGroup)
		{
			for (int32 i = 0; i < Count; ++i)
			{
				OutGroup[i] = i;
			}

			// Neighbours sharing a root are one front; a face may span fronts of different sheets and what one
			// front agrees to must not be granted to another
			for (int32 i = 0; i < Count; ++i)
			{
				for (int32 j = i + 1; j < Count; ++j)
				{
					if (OutGroup[i] != OutGroup[j] && (Neighbour[i] == Neighbour[j] || Connected(Neighbour[i], Neighbour[j])))
					{
						const int32 From = OutGroup[j];
						for (int32 k = 0; k < Count; ++k)
						{
							if (OutGroup[k] == From)
							{
								OutGroup[k] = OutGroup[i];
							}
						}
					}
				}
			}
		}

		int32 InheritFace(int32 Cell, int32 Face, int32 Ring, bool& bHasParent, int32& OutParent)
		{
			int32 Axis = 0;
			int32 Sign = 0;
			DilationFace(Face, Axis, Sign);
			const int32 Bit = DilationAxisBit(Axis);

			int32 Donation[GDilationFaceCorners];
			int32 Ours[GDilationFaceCorners];
			int32 Neighbour[GDilationFaceCorners];
			int32 Count = 0;

			for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
			{
				const bool bOnFace = ((Corner & Bit) != 0) == (Sign > 0);
				if (!bOnFace)
				{
					continue;
				}

				int32 Px = 0;
				int32 Py = 0;
				int32 Pz = 0;
				const int32 Across = NeighbourAcross(Cells[Cell], Face, Corner, Px, Py, Pz);
				if (Across == GDilationNone || Cells[Across].Ring >= Ring)
				{
					continue;
				}

				Ours[Count] = Corner;
				Donation[Count] = Find(DonationAt(Across, Px, Py, Pz));
				Neighbour[Count] = Across;
				++Count;
			}

			if (Count == 0)
			{
				return GDilationFaceNoParent;
			}

			OutParent = Neighbour[0];

			int32 Group[GDilationFaceCorners];
			GroupNeighbours(Neighbour, Count, Group);

			int32 Status = 0;
			for (int32 g = 0; g < Count; ++g)
			{
				if (Group[g] != g)
				{
					continue;
				}

				int32 Agree = 0;
				int32 Disagree = 0;
				for (int32 i = 0; i < Count; ++i)
				{
					if (Group[i] != g)
					{
						continue;
					}

					const int32 Current = Cells[Cell].Dof[Ours[i]];
					if (Current == GDilationNone)
					{
						continue;
					}

					if (Find(Current) == Donation[i])
					{
						++Agree;
					}
					else if (EquivalentDerived(Find(Current), Donation[i]))
					{
						Union(Current, Donation[i]);
						++Agree;
					}
					else
					{
						++Disagree;
					}
				}

				if (Disagree > 0)
				{
					Status |= GDilationFaceCut;
					continue;
				}

				if (Agree == 0 && bHasParent)
				{
					Status |= GDilationFaceUnrelated;
					continue;
				}

				for (int32 i = 0; i < Count; ++i)
				{
					if (Group[i] == g)
					{
						Cells[Cell].Dof[Ours[i]] = Donation[i];
					}
				}

				bHasParent = true;
				Status |= GDilationFaceAccepted;
			}

			return Status;
		}

		double LeafDistance2(int32 Leaf, double Cx, double Cy, double Cz) const
		{
			const int32 Shift = MaxDepth - In->LeafDepth(Leaf);
			const double Half = 0.5 * static_cast<double>(1 << Shift);
			const double Dx = static_cast<double>(In->LeafI(Leaf, 0) << Shift) + Half - Cx;
			const double Dy = static_cast<double>(In->LeafI(Leaf, 1) << Shift) + Half - Cy;
			const double Dz = static_cast<double>(In->LeafI(Leaf, 2) << Shift) + Half - Cz;

			return Dx * Dx + Dy * Dy + Dz * Dz;
		}

		Vec2 EvalLeafClamped(int32 Leaf, int32 Px, int32 Py, int32 Pz) const
		{
			return EvalLeafAt(Leaf, Vec3(Px, Py, Pz));
		}

		Vec2 EvalLeafAt(int32 Leaf, const Vec3& Fine) const
		{
			const int32 Shift = MaxDepth - In->LeafDepth(Leaf);
			const double Size = static_cast<double>(1 << Shift);

			// The leaf's field continued to the nearest point of its cube: the extrusion the growth stands for
			const double Tx = std::min(1.0, std::max(0.0, (Fine.x() - static_cast<double>(In->LeafI(Leaf, 0) << Shift)) / Size));
			const double Ty = std::min(1.0, std::max(0.0, (Fine.y() - static_cast<double>(In->LeafI(Leaf, 1) << Shift)) / Size));
			const double Tz = std::min(1.0, std::max(0.0, (Fine.z() - static_cast<double>(In->LeafI(Leaf, 2) << Shift)) / Size));

			Vec2 Out = Vec2::Zero();
			for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
			{
				int32 Cx = 0;
				int32 Cy = 0;
				int32 Cz = 0;
				DilationCornerOffset(Corner, Cx, Cy, Cz);

				const double Wx = Cx ? Tx : 1.0 - Tx;
				const double Wy = Cy ? Ty : 1.0 - Ty;
				const double Wz = Cz ? Tz : 1.0 - Tz;

				Out += (Wx * Wy * Wz) * In->CornerValues.row(In->LeafCorner(Leaf, Corner)).transpose();
			}

			return Out;
		}

		void AdoptHanging(int32 Cell, int32 Face, int32 Ring)
		{
			int32 Axis = 0;
			int32 Sign = 0;
			DilationFace(Face, Axis, Sign);

			const FDilationCell& C = Cells[Cell];
			const int32 Shift = MaxDepth - C.Depth;
			const int32 CSize = 1 << Shift;
			const int32 Origin[3] = { C.X << Shift, C.Y << Shift, C.Z << Shift };
			const int32 Plane = Origin[Axis] + (Sign > 0 ? CSize : 0);
			const int32 U = (Axis == 0) ? 1 : 0;
			const int32 V = (Axis == 2) ? 1 : 2;

			// Finer older cells across the face hold corners inside it; those corners are hanging on this
			// face and must read its interpolation, or the field tears along the transition
			FinerCellsAcross(C.Depth, C.X, C.Y, C.Z, Face, AcrossScratch);
			for (const int32 Neighbour : AcrossScratch)
			{
				if (Cells[Neighbour].Ring >= Ring || !Connected(Cell, Neighbour))
				{
					continue;
				}

				for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
				{
					int32 Px = 0;
					int32 Py = 0;
					int32 Pz = 0;
					CornerPosition(Cells[Neighbour], Corner, Px, Py, Pz);

					const int32 P[3] = { Px, Py, Pz };
					if (P[Axis] != Plane)
					{
						continue;
					}

					const bool bCornerU = P[U] == Origin[U] || P[U] == Origin[U] + CSize;
					const bool bCornerV = P[V] == Origin[V] || P[V] == Origin[V] + CSize;
					if (bCornerU && bCornerV)
					{
						continue;
					}

					const int32 Existing = CellRoot(Neighbour, Corner);
					const int32 Gift = Find(DonationAt(Cell, Px, Py, Pz));
					if (Existing == Gift || DofRank[Existing] == GDilationRankPinned)
					{
						continue;
					}

					Union(Existing, Gift);
				}
			}
		}

		bool CoupleFace(int32 Cell, int32 Face, int32 Ring)
		{
			int32 Axis = 0;
			int32 Sign = 0;
			DilationFace(Face, Axis, Sign);
			const int32 Bit = DilationAxisBit(Axis);

			int32 PairA[GDilationFaceCorners];
			int32 PairB[GDilationFaceCorners];
			int32 Neighbour[GDilationFaceCorners];
			int32 Count = 0;

			for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
			{
				const bool bOnFace = ((Corner & Bit) != 0) == (Sign > 0);
				if (!bOnFace)
				{
					continue;
				}

				int32 Px = 0;
				int32 Py = 0;
				int32 Pz = 0;
				const int32 Across = NeighbourAcross(Cells[Cell], Face, Corner, Px, Py, Pz);
				if (Across == GDilationNone || Cells[Across].Ring != Ring)
				{
					continue;
				}

				PairA[Count] = CellRoot(Cell, Corner);
				PairB[Count] = Find(DonationAt(Across, Px, Py, Pz));
				Neighbour[Count] = Across;
				++Count;
			}

			int32 Group[GDilationFaceCorners];
			GroupNeighbours(Neighbour, Count, Group);

			bool bChanged = false;
			for (int32 g = 0; g < Count; ++g)
			{
				if (Group[g] != g)
				{
					continue;
				}

				int32 Agree = 0;
				int32 Disagree = 0;
				for (int32 i = 0; i < Count; ++i)
				{
					if (Group[i] != g)
					{
						continue;
					}

					const int32 Ra = PairA[i];
					const int32 Rb = PairB[i];

					// A shared derived corner means both cells read the same face of the same cell, evidence as
					// good as a shared older root
					if (Ra == Rb)
					{
						if (DofRing[Ra] < Ring || DofRank[Ra] == GDilationRankDerived)
						{
							++Agree;
						}
					}
					else if (DofRing[Ra] < Ring && DofRing[Rb] < Ring)
					{
						++Disagree;
					}
					else if (DofRank[Ra] == GDilationRankDerived && DofRank[Rb] == GDilationRankDerived)
					{
						if (EquivalentDerived(Ra, Rb))
						{
							++Agree;
						}
						else
						{
							++Disagree;
						}
					}
				}

				if (Agree == 0 || Disagree > 0)
				{
					continue;
				}

				for (int32 i = 0; i < Count; ++i)
				{
					if (Group[i] == g)
					{
						bChanged |= Union(PairA[i], PairB[i]);
					}
				}
			}

			return bChanged;
		}

		bool HasOlderNeighbour(const FDilationCell& Cell, int32 Ring) const
		{
			for (int32 Face = 0; Face < GDilationFaces; ++Face)
			{
				int32 Axis = 0;
				int32 Sign = 0;
				DilationFace(Face, Axis, Sign);
				const int32 Bit = DilationAxisBit(Axis);

				for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
				{
					const bool bOnFace = ((Corner & Bit) != 0) == (Sign > 0);
					if (!bOnFace)
					{
						continue;
					}

					int32 Px = 0;
					int32 Py = 0;
					int32 Pz = 0;
					const int32 Neighbour = NeighbourAcross(Cell, Face, Corner, Px, Py, Pz);
					if (Neighbour != GDilationNone && Cells[Neighbour].Ring < Ring)
					{
						return true;
					}
				}
			}

			return false;
		}

		void CollectFinerAcross(const FDilationCoord& Node, int32 Depth, int32 Face, std::vector<int32>& OutCells) const
		{
			const int64 Key = DilationKey(Node.Depth, Node.X, Node.Y, Node.Z);
			const auto It = Sites.find(Key);
			if (It != Sites.end() && It->second >= 0)
			{
				if (Node.Depth > Depth)
				{
					OutCells.push_back(It->second);
				}
				return;
			}

			// Nothing occupied below?
			if (Node.Depth >= MaxDepth || Interior.find(Key) == Interior.end())
			{
				return;
			}

			int32 Axis = 0;
			int32 Sign = 0;
			DilationFace(Face, Axis, Sign);
			for (int32 Child = 0; Child < GDilationCorners; ++Child)
			{
				int32 Offset[3] = { 0, 0, 0 };
				DilationCornerOffset(Child, Offset[0], Offset[1], Offset[2]);
				if (Offset[Axis] != (Sign > 0 ? 0 : 1))
				{
					continue;
				}

				FDilationCoord Next;
				Next.Depth = Node.Depth + 1;
				Next.X = 2 * Node.X + Offset[0];
				Next.Y = 2 * Node.Y + Offset[1];
				Next.Z = 2 * Node.Z + Offset[2];
				CollectFinerAcross(Next, Depth, Face, OutCells);
			}
		}

		void FinerCellsAcross(int32 Depth, int32 X, int32 Y, int32 Z, int32 Face, std::vector<int32>& OutCells) const
		{
			OutCells.clear();

			int32 Axis = 0;
			int32 Sign = 0;
			DilationFace(Face, Axis, Sign);

			// The occupied cells finer than the depth against the face, walked down the tree from the neighbour
			// block rather than probed at the finest resolution
			const int32 GridSize = 1 << Depth;
			FDilationCoord Node;
			Node.Depth = Depth;
			Node.X = X + (Axis == 0 ? Sign : 0);
			Node.Y = Y + (Axis == 1 ? Sign : 0);
			Node.Z = Z + (Axis == 2 ? Sign : 0);
			if (Node.X < 0 || Node.Y < 0 || Node.Z < 0 || Node.X >= GridSize || Node.Y >= GridSize || Node.Z >= GridSize)
			{
				return;
			}

			CollectFinerAcross(Node, Depth, Face, OutCells);
		}

		bool FinerSourceAcross(int32 Depth, int32 X, int32 Y, int32 Z)
		{
			for (int32 Face = 0; Face < GDilationFaces; ++Face)
			{
				FinerCellsAcross(Depth, X, Y, Z, Face, AcrossScratch);
				for (const int32 Neighbour : AcrossScratch)
				{
					if (Cells[Neighbour].Ring == 0)
					{
						return true;
					}
				}
			}

			return false;
		}

		void InheritFaces(int32 Cell, int32 Ring, int32* OutStatus, int32* OutParent)
		{
			bool bHasParent = false;
			bool bProgress = false;
			for (int32 Face = 0; Face < GDilationFaces; ++Face)
			{
				OutParent[Face] = GDilationNone;
				OutStatus[Face] = InheritFace(Cell, Face, Ring, bHasParent, OutParent[Face]);
				bProgress |= (OutStatus[Face] & GDilationFaceAccepted) != 0;
			}

			// A face that shares no root with the cell is only unrelated once every other face has had its
			// say: the face toward the previous ring may be the one that links them
			while (bProgress)
			{
				bProgress = false;
				for (int32 Face = 0; Face < GDilationFaces; ++Face)
				{
					if (OutStatus[Face] & GDilationFaceUnrelated)
					{
						const int32 Before = OutStatus[Face];
						OutStatus[Face] = InheritFace(Cell, Face, Ring, bHasParent, OutParent[Face]);
						bProgress |= OutStatus[Face] != Before;
					}
				}
			}

			for (int32 Face = 0; Face < GDilationFaces; ++Face)
			{
				if (OutStatus[Face] & GDilationFaceCut)
				{
					++RefusedCut;
				}
				if (OutStatus[Face] & GDilationFaceUnrelated)
				{
					++RefusedUnrelated;
				}
			}
		}

		void ChooseLineage(int32 Cell, const int32* Parent)
		{
			const FDilationCell& C = Cells[Cell];
			const double Half = 0.5 * static_cast<double>(Size(C.Depth));
			const double Cx = static_cast<double>(C.X << (MaxDepth - C.Depth)) + Half;
			const double Cy = static_cast<double>(C.Y << (MaxDepth - C.Depth)) + Half;
			const double Cz = static_cast<double>(C.Z << (MaxDepth - C.Depth)) + Half;

			// The geometry a grown cell stands in for is the nearest of its parents' leaves, so the lineage
			// tracks the closest surface rather than the face order
			double BestDistance2 = 0.0;
			for (int32 Face = 0; Face < GDilationFaces; ++Face)
			{
				if (Parent[Face] == GDilationNone || Cells[Parent[Face]].Leaf == GDilationNone)
				{
					continue;
				}

				const double Distance2 = LeafDistance2(Cells[Parent[Face]].Leaf, Cx, Cy, Cz);
				if (Cells[Cell].Leaf == GDilationNone || Distance2 < BestDistance2)
				{
					Cells[Cell].Leaf = Cells[Parent[Face]].Leaf;
					BestDistance2 = Distance2;
				}
			}
		}

		void IndexRing(int32 Cell, const int32* Parent)
		{
			int32 Nearest = GDilationNone;
			for (int32 Face = 0; Face < GDilationFaces; ++Face)
			{
				if (Parent[Face] != GDilationNone && (Nearest == GDilationNone || Cells[Parent[Face]].RingIndex < Nearest))
				{
					Nearest = Cells[Parent[Face]].RingIndex;
				}
			}

			Cells[Cell].RingIndex = Nearest == GDilationNone ? 1 : Nearest + 1;
		}

		void SeedFreshCorners(int32 Cell, int32 Ring)
		{
			Vec2 Mean = Vec2::Zero();
			int32 Inherited = 0;
			for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
			{
				if (Cells[Cell].Dof[Corner] != GDilationNone)
				{
					Mean += Evaluate(Cells[Cell].Dof[Corner]);
					++Inherited;
				}
			}
			if (Inherited > 0)
			{
				Mean /= static_cast<double>(Inherited);
			}

			// Fresh corners take the lineage leaf's field continued to their position, the mean of what was
			// inherited without one: the extrusion the growth stands for, and the value they keep if the
			// solve fails
			for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
			{
				if (Cells[Cell].Dof[Corner] != GDilationNone)
				{
					continue;
				}

				Vec2 Seed = Mean;
				if (Cells[Cell].Leaf != GDilationNone)
				{
					int32 Px = 0;
					int32 Py = 0;
					int32 Pz = 0;
					CornerPosition(Cells[Cell], Corner, Px, Py, Pz);
					Seed = EvalLeafClamped(Cells[Cell].Leaf, Px, Py, Pz);
				}

				Cells[Cell].Dof[Corner] = AddDof(Seed, GDilationRankFree, Ring);
				DofSheet[Cells[Cell].Dof[Corner]] = CellSheet(Cell);
			}
		}

		void PlaceCandidate(int32 Depth, int32 X, int32 Y, int32 Z, int32 Ring, bool bSplit, std::vector<int32>& RingCells)
		{
			if (Occupied(Depth, X, Y, Z) || AncestorOccupied(Depth, X, Y, Z))
			{
				return;
			}

			// Finer cells already stand inside this footprint, or finer source leaves pin corners inside one of
			// its faces that no coarse face can interpolate: fill it at the finer depth instead
			const int64 Key = DilationKey(Depth, X, Y, Z);
			if (Interior.find(Key) != Interior.end() || FinerSourceAcross(Depth, X, Y, Z))
			{
				Sites[Key] = GDilationSplit;
				const double ChildSize = DilationCellSize(Settings.RootSize, Depth + 1);
				for (int32 Child = 0; Child < GDilationCorners; ++Child)
				{
					int32 Cx = 0;
					int32 Cy = 0;
					int32 Cz = 0;
					DilationCornerOffset(Child, Cx, Cy, Cz);

					// A child wholly beyond the distance is nothing the region asked for
					const Vec3 Min = In->Origin + Vec3(2 * X + Cx, 2 * Y + Cy, 2 * Z + Cz) * ChildSize;
					if (!Bvh->BoxWithin(Min, Min + Vec3(ChildSize, ChildSize, ChildSize), Settings.Distance))
					{
						continue;
					}

					PlaceCandidate(Depth + 1, 2 * X + Cx, 2 * Y + Cy, 2 * Z + Cz, Ring, /*bSplit*/ true, RingCells);
				}

				return;
			}

			FDilationCell Cell;
			Cell.Depth = Depth;
			Cell.X = X;
			Cell.Y = Y;
			Cell.Z = Z;
			Cell.Ring = Ring;

			// A split child nothing older touches would float free of the field: leave it marked for the
			// ring that reaches it through a face
			if (bSplit && !HasOlderNeighbour(Cell, Ring))
			{
				Sites.emplace(Key, GDilationVacant);
				return;
			}

			const int32 Index = PlaceCell(Cell);

			int32 Status[GDilationFaces];
			int32 Parent[GDilationFaces];
			InheritFaces(Index, Ring, Status, Parent);
			ChooseLineage(Index, Parent);
			IndexRing(Index, Parent);
			SeedFreshCorners(Index, Ring);

			// Only with every corner assigned can the accepted faces take in the hanging corners of the finer
			// cells across them
			for (int32 Face = 0; Face < GDilationFaces; ++Face)
			{
				if (Status[Face] & GDilationFaceAccepted)
				{
					AdoptHanging(Index, Face, Ring);
				}
			}

			RingCells.push_back(Index);
		}

		void EnqueueBelow(const FDilationCoord& Site, int32 Face, int32 Ring, std::map<int32, std::vector<FDilationCoord>>& Pending)
		{
			const int64 Key = DilationKey(Site.Depth, Site.X, Site.Y, Site.Z);
			const auto It = Sites.find(Key);
			if (It != Sites.end())
			{
				if (It->second == GDilationVacant)
				{
					It->second = GDilationQueued;
					Pending[Ring + Size(Site.Depth)].push_back(Site);
				}
				if (It->second != GDilationSplit)
				{
					return;
				}
			}
			else if (MarkedBelow.find(Key) == MarkedBelow.end())
			{
				return;
			}

			// Split, or marked somewhere below: the children against the face
			int32 Axis = 0;
			int32 Sign = 0;
			DilationFace(Face, Axis, Sign);
			for (int32 Child = 0; Child < GDilationCorners; ++Child)
			{
				int32 Offset[3] = { 0, 0, 0 };
				DilationCornerOffset(Child, Offset[0], Offset[1], Offset[2]);
				if (Offset[Axis] != (Sign > 0 ? 0 : 1))
				{
					continue;
				}

				FDilationCoord Next;
				Next.Depth = Site.Depth + 1;
				Next.X = 2 * Site.X + Offset[0];
				Next.Y = 2 * Site.Y + Offset[1];
				Next.Z = 2 * Site.Z + Offset[2];
				EnqueueBelow(Next, Face, Ring, Pending);
			}
		}

		void Enqueue(int32 Cell, std::map<int32, std::vector<FDilationCoord>>& Pending)
		{
			const FDilationCell& C = Cells[Cell];
			const int32 GridSize = 1 << C.Depth;

			for (int32 Face = 0; Face < GDilationFaces; ++Face)
			{
				int32 Axis = 0;
				int32 Sign = 0;
				DilationFace(Face, Axis, Sign);

				const int32 N[3] = { C.X + (Axis == 0 ? Sign : 0), C.Y + (Axis == 1 ? Sign : 0), C.Z + (Axis == 2 ? Sign : 0) };
				if (N[0] < 0 || N[1] < 0 || N[2] < 0 || N[0] >= GridSize || N[1] >= GridSize || N[2] >= GridSize)
				{
					continue;
				}

				// The coarsest marked site covering the neighbour is the candidate, so growth advances at the
				// coarsest depth the marks allow whatever depth it advances from; a split site is looked through
				bool bFound = false;
				for (int32 Depth = 0; Depth <= C.Depth && !bFound; ++Depth)
				{
					const int32 Up = C.Depth - Depth;
					FDilationCoord Site;
					Site.Depth = Depth;
					Site.X = N[0] >> Up;
					Site.Y = N[1] >> Up;
					Site.Z = N[2] >> Up;

					const auto It = Sites.find(DilationKey(Depth, Site.X, Site.Y, Site.Z));
					if (It == Sites.end() || It->second == GDilationSplit)
					{
						continue;
					}

					if (It->second == GDilationVacant)
					{
						It->second = GDilationQueued;
						Pending[C.Ring + Size(Depth)].push_back(Site);
					}

					bFound = true;
				}

				// Nothing stands or waits at the neighbour's depth or above: finer cells may wait against the face
				// under a split site or a finer mark, and no finer cell would ever reach them from this side
				if (!bFound)
				{
					FDilationCoord Site;
					Site.Depth = C.Depth;
					Site.X = N[0];
					Site.Y = N[1];
					Site.Z = N[2];
					EnqueueBelow(Site, Face, C.Ring, Pending);
				}
			}
		}

		void Grow()
		{
			std::map<int32, std::vector<FDilationCoord>> Pending;
			std::vector<FDilationCoord> Candidates;
			std::vector<int32> RingCells;

			for (int32 Cell = 0; Cell < SourceCells; ++Cell)
			{
				Enqueue(Cell, Pending);
			}

			while (!Pending.empty())
			{
				const int32 Ring = Pending.begin()->first;
				Candidates = std::move(Pending.begin()->second);
				Pending.erase(Pending.begin());

				// Finer cells first so a coarse candidate sees what already stands in its footprint, then
				// Z-major so which parent a contested cell takes is a property of the geometry
				std::sort(Candidates.begin(), Candidates.end(), [](const FDilationCoord& A, const FDilationCoord& B)
				{
					if (A.Depth != B.Depth)
					{
						return A.Depth > B.Depth;
					}
					if (A.Z != B.Z)
					{
						return A.Z < B.Z;
					}
					if (A.Y != B.Y)
					{
						return A.Y < B.Y;
					}
					return A.X < B.X;
				});

				RingCells.clear();
				for (const FDilationCoord& Site : Candidates)
				{
					PlaceCandidate(Site.Depth, Site.X, Site.Y, Site.Z, Ring, /*bSplit*/ false, RingCells);
				}

				bool bChanged = true;
				while (bChanged)
				{
					bChanged = false;

					for (const int32 Cell : RingCells)
					{
						for (int32 Face = 0; Face < GDilationFaces; ++Face)
						{
							bChanged |= CoupleFace(Cell, Face, Ring);
						}
					}
				}

				for (const int32 Cell : RingCells)
				{
					Enqueue(Cell, Pending);
				}
			}

			GrownCells = static_cast<int32>(Cells.size()) - SourceCells;
		}

		void CollectUnknown(int32 Dof)
		{
			const int32 Root = Find(Dof);

			switch (DofRank[Root])
			{
			case GDilationRankPinned:
				return;
			case GDilationRankDerived:
			{
				const FDilationDerived& Entry = Derived[DofDerived[Root]];
				for (int32 i = 0; i < Entry.Count; ++i)
				{
					CollectUnknown(Terms[Entry.First + i].Dof);
				}
				return;
			}
			default:
				if (Unknown[Root] == GDilationNone)
				{
					Unknown[Root] = static_cast<int32>(UnknownDof.size());
					UnknownDof.push_back(Root);
				}
				return;
			}
		}

		void AppendForm(int32 Dof, double Scale, std::vector<FDilationTerm>& Form, Vec2& Constant)
		{
			const int32 Root = Find(Dof);

			switch (DofRank[Root])
			{
			case GDilationRankPinned:
				Constant += Scale * DofValue[Root];
				return;
			case GDilationRankDerived:
			{
				const FDilationDerived& Entry = Derived[DofDerived[Root]];
				for (int32 i = 0; i < Entry.Count; ++i)
				{
					AppendForm(Terms[Entry.First + i].Dof, Scale * Terms[Entry.First + i].Weight, Form, Constant);
				}
				return;
			}
			default:
			{
				FDilationTerm Term;
				Term.Dof = Unknown[Root];
				Term.Weight = Scale;
				Form.push_back(Term);
				return;
			}
			}
		}

		Vec2 FootUv(int32 Tri, const Vec3& Bary) const
		{
			return Bary.x() * In->SurfaceUv.row(In->SurfaceF(Tri, 0)).transpose()
				+ Bary.y() * In->SurfaceUv.row(In->SurfaceF(Tri, 1)).transpose()
				+ Bary.z() * In->SurfaceUv.row(In->SurfaceF(Tri, 2)).transpose();
		}

		Vec3 FootPosition(int32 Tri, const Vec3& Bary) const
		{
			return Bary.x() * In->SurfaceV.row(In->SurfaceF(Tri, 0)).transpose()
				+ Bary.y() * In->SurfaceV.row(In->SurfaceF(Tri, 1)).transpose()
				+ Bary.z() * In->SurfaceV.row(In->SurfaceF(Tri, 2)).transpose();
		}

		static int32 SheetRoot(std::vector<int32>& Parent, int32 Vert)
		{
			while (Parent[Vert] != Vert)
			{
				Parent[Vert] = Parent[Parent[Vert]];
				Vert = Parent[Vert];
			}

			return Vert;
		}

		void BuildSheets()
		{
			const int32 VertCount = static_cast<int32>(In->SurfaceV.rows());
			const int32 TriCount = static_cast<int32>(In->SurfaceF.rows());
			std::vector<int32> Parent(VertCount);
			for (int32 Vert = 0; Vert < VertCount; ++Vert)
			{
				Parent[Vert] = Vert;
			}

			// A sheet is a component of the surface through shared vertices; a seam duplicates its vertices, so
			// one sheet carries one continuous uv patch
			for (int32 Tri = 0; Tri < TriCount; ++Tri)
			{
				for (int32 Corner = 1; Corner < 3; ++Corner)
				{
					const int32 A = SheetRoot(Parent, In->SurfaceF(Tri, 0));
					const int32 B = SheetRoot(Parent, In->SurfaceF(Tri, Corner));
					if (A != B)
					{
						Parent[std::max(A, B)] = std::min(A, B);
					}
				}
			}

			std::vector<int32> Index(VertCount, GDilationNone);
			TriSheet.assign(TriCount, GDilationNone);
			SheetCount = 0;
			for (int32 Tri = 0; Tri < TriCount; ++Tri)
			{
				const int32 Root = SheetRoot(Parent, In->SurfaceF(Tri, 0));
				if (Index[Root] == GDilationNone)
				{
					Index[Root] = SheetCount++;
				}
				TriSheet[Tri] = Index[Root];
			}
		}

		bool FootOnSheet(const Vec3& P, int32 Sheet, int32& OutTri, Vec3& OutBary) const
		{
			double Distance2 = 0.0;
			const auto OnSheet = [this, Sheet](int32 Candidate) { return Sheet == GDilationNone || TriSheet[Candidate] == Sheet; };

			return Bvh->ClosestWhere(P, OnSheet, OutTri, OutBary, Distance2);
		}

		bool TriangleNearUv(int32 Tri, const Vec2& Guess, double Tolerance) const
		{
			Vec2 Lo = In->SurfaceUv.row(In->SurfaceF(Tri, 0)).transpose();
			Vec2 Hi = Lo;
			for (int32 Corner = 1; Corner < 3; ++Corner)
			{
				const Vec2 Uv = In->SurfaceUv.row(In->SurfaceF(Tri, Corner)).transpose();
				Lo = Lo.cwiseMin(Uv);
				Hi = Hi.cwiseMax(Uv);
			}

			const Vec2 Gap = (Lo - Guess).cwiseMax(Guess - Hi).cwiseMax(0.0);

			return Gap.norm() <= Tolerance;
		}

		bool FootOnSide(const Vec3& P, int32 Sheet, const Vec2& Guess, double Tolerance, double Reach, int32& OutTri, Vec3& OutBary) const
		{
			if (!FootOnSheet(P, Sheet, OutTri, OutBary))
			{
				return false;
			}

			// A slit leaves one sheet with two uvs at one place; the nearest foot serves when its uv agrees with
			// what the cell already holds, otherwise the nearest among the triangles whose uvs do. Nothing on
			// the surface agreeing with the cell is no reason to leave the corner without a foot: the nearest
			// point is then the answer, and a cell it disagrees with is split
			const double NearestDistance2 = (FootPosition(OutTri, OutBary) - P).squaredNorm();
			if ((FootUv(OutTri, OutBary) - Guess).norm() <= Tolerance)
			{
				return true;
			}

			int32 SideTri = GDilationNone;
			Vec3 SideBary = Vec3::Zero();
			double Distance2 = 0.0;
			const auto OnSide = [this, Sheet, &Guess, Tolerance](int32 Candidate)
			{
				return (Sheet == GDilationNone || TriSheet[Candidate] == Sheet) && TriangleNearUv(Candidate, Guess, Tolerance);
			};
			if (Bvh->ClosestWhere(P, OnSide, SideTri, SideBary, Distance2) && (FootUv(SideTri, SideBary) - Guess).norm() <= Tolerance
				&& std::sqrt(Distance2) <= std::sqrt(NearestDistance2) + Reach)
			{
				OutTri = SideTri;
				OutBary = SideBary;
			}

			return true;
		}

		bool CellSideGuess(int32 Cell, Vec2& OutGuess, double& OutTolerance)
		{
			Vec2 Sum = Vec2::Zero();
			int32 Count = 0;
			for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
			{
				const int32 Root = CellRoot(Cell, Corner);
				if (DofRank[Root] == GDilationRankPinned)
				{
					Sum += Evaluate(Root);
					++Count;
				}
			}
			if (Count == 0)
			{
				// Nothing pinned in the cell: the side is that of the surface nearest its centre, one answer for
				// all its corners rather than a side per corner
				const FDilationCell& C = Cells[Cell];
				const int32 Shift = MaxDepth - C.Depth;
				const double Half = 0.5 * static_cast<double>(1 << Shift);
				const Vec3 Center = In->Origin + Vec3((C.X << Shift) + Half, (C.Y << Shift) + Half, (C.Z << Shift) + Half) * DilationCellSize(Settings.RootSize, MaxDepth);
				int32 Tri = GDilationNone;
				Vec3 Bary = Vec3::Zero();
				if (!FootOnSheet(Center, CellSheet(Cell), Tri, Bary))
				{
					return false;
				}

				OutGuess = FootUv(Tri, Bary);
				OutTolerance = GDilationSideSeed;

				return true;
			}

			// The cell's own pinned corners say which side it is on; their spread sizes the tolerance
			OutGuess = Sum / static_cast<double>(Count);
			double Spread = 0.0;
			for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
			{
				const int32 Root = CellRoot(Cell, Corner);
				if (DofRank[Root] == GDilationRankPinned)
				{
					Spread = std::max(Spread, (Evaluate(Root) - OutGuess).norm());
				}
			}
			OutTolerance = std::max(GDilationSideFloor, GDilationSideSpread * Spread);

			return true;
		}

		double LeafGap(int32 Leaf, int32 Tri, const Vec3& Bary) const
		{
			const double FineSize = DilationCellSize(Settings.RootSize, MaxDepth);
			const Vec3 Fine = (FootPosition(Tri, Bary) - In->Origin) / FineSize;

			return (EvalLeafAt(Leaf, Fine) - FootUv(Tri, Bary)).norm();
		}

		bool FootNearLeaf(int32 Leaf, int32 Tri, const Vec3& Bary) const
		{
			const double FineSize = DilationCellSize(Settings.RootSize, MaxDepth);
			const int32 Shift = MaxDepth - In->LeafDepth(Leaf);
			const double Size = static_cast<double>(1 << Shift);
			const Vec3 Fine = (FootPosition(Tri, Bary) - In->Origin) / FineSize;

			// Within the leaf's cube grown by half its side on every face
			for (int32 k = 0; k < 3; ++k)
			{
				const double Lo = static_cast<double>(In->LeafI(Leaf, k) << Shift);
				if (Fine[k] < Lo - 0.5 * Size || Fine[k] > Lo + 1.5 * Size)
				{
					return false;
				}
			}

			return true;
		}

		void AssignLeafSheets()
		{
			const int32 LeafCount = static_cast<int32>(In->LeafDepth.size());
			LeafSheet.assign(LeafCount, GDilationNone);
			if (SheetCount > 1)
			{
				const double FineSize = DilationCellSize(Settings.RootSize, MaxDepth);
				const int32 Probes = std::min(SheetCount, GDilationSheetProbeMax);

				// A leaf's field interpolates the uvs of its own sheet, so the sheet is the one whose nearest foot
				// the leaf's field reproduces; the nearest foot overall is tried first and another sheet only
				// takes over from within the leaf, so an unreliable field cannot send the leaf far afield
				for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
				{
					const int32 Shift = MaxDepth - In->LeafDepth(Leaf);
					const double Half = 0.5 * static_cast<double>(1 << Shift);
					const Vec3 Center = In->Origin + Vec3((In->LeafI(Leaf, 0) << Shift) + Half, (In->LeafI(Leaf, 1) << Shift) + Half, (In->LeafI(Leaf, 2) << Shift) + Half) * FineSize;

					int32 Tri = GDilationNone;
					Vec3 Bary = Vec3::Zero();
					if (!FootOnSheet(Center, GDilationNone, Tri, Bary))
					{
						continue;
					}

					const int32 Nearest = TriSheet[Tri];
					double BestGap = LeafGap(Leaf, Tri, Bary);
					LeafSheet[Leaf] = Nearest;
					for (int32 Sheet = 0; Sheet < Probes && BestGap > GDilationSheetTolerance; ++Sheet)
					{
						if (Sheet == Nearest || !FootOnSheet(Center, Sheet, Tri, Bary) || !FootNearLeaf(Leaf, Tri, Bary))
						{
							continue;
						}

						const double Gap = LeafGap(Leaf, Tri, Bary);
						if (Gap < BestGap)
						{
							BestGap = Gap;
							LeafSheet[Leaf] = Sheet;
						}
					}
				}
			}

			// Undetermined source corners take their leaf's sheet
			for (int32 Cell = 0; Cell < SourceCells; ++Cell)
			{
				for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
				{
					const int32 Dof = Cells[Cell].Dof[Corner];
					if (DofRank[Dof] == GDilationRankFree && DofSheet[Dof] == GDilationNone)
					{
						DofSheet[Dof] = CellSheet(Cell);
					}
				}
			}
		}

		int32 CellSheet(int32 Cell) const
		{
			const int32 Leaf = Cells[Cell].Leaf;

			return Leaf == GDilationNone || LeafSheet.empty() ? GDilationNone : LeafSheet[Leaf];
		}

		void PinToSurface()
		{
			const int32 DofCount = static_cast<int32>(DofValue.size());
			const int32 CellCount = static_cast<int32>(Cells.size());
			const double FineSize = DilationCellSize(Settings.RootSize, MaxDepth);
			std::vector<char> Visited(DofCount, 0);

			// Every free root once, at the first cell corner that resolves to it: its value is the uv of the
			// nearest surface point on its sheet and on its cell's side, the projection the grown field is to
			// hold; the side is the cell's pinned corners where it has them, the corner's seed otherwise
			for (int32 Cell = 0; Cell < CellCount; ++Cell)
			{
				Vec2 Guess = Vec2::Zero();
				double Tolerance = GDilationSideSeed;
				const bool bCellGuess = CellSideGuess(Cell, Guess, Tolerance);

				for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
				{
					const int32 Root = CellRoot(Cell, Corner);
					if (Visited[Root] || DofRank[Root] != GDilationRankFree)
					{
						continue;
					}
					Visited[Root] = 1;
					++Unknowns;

					int32 Px = 0;
					int32 Py = 0;
					int32 Pz = 0;
					CornerPosition(Cells[Cell], Corner, Px, Py, Pz);

					const Vec2 Side = bCellGuess ? Guess : DofValue[Root];
					const double SideTolerance = bCellGuess ? Tolerance : GDilationSideSeed;
					const double Reach = GDilationSideReachCells * DilationCellSize(Settings.RootSize, Cells[Cell].Depth);
					int32 Tri = GDilationNone;
					Vec3 Bary = Vec3::Zero();
					if (!FootOnSide(In->Origin + Vec3(Px, Py, Pz) * FineSize, DofSheet[Root], Side, SideTolerance, Reach, Tri, Bary))
					{
						continue;
					}

					DofValue[Root] = FootUv(Tri, Bary);
					DofRank[Root] = GDilationRankPinned;
					DofTargeted[Root] = 1;
					++PullTargets;
				}
			}
		}

		Vec2 EvalCellAt(int32 Cell, const Vec3& Fine)
		{
			const FDilationCell& C = Cells[Cell];
			const int32 Shift = MaxDepth - C.Depth;
			const double Size = static_cast<double>(1 << Shift);
			const double Tx = std::min(1.0, std::max(0.0, (Fine.x() - static_cast<double>(C.X << Shift)) / Size));
			const double Ty = std::min(1.0, std::max(0.0, (Fine.y() - static_cast<double>(C.Y << Shift)) / Size));
			const double Tz = std::min(1.0, std::max(0.0, (Fine.z() - static_cast<double>(C.Z << Shift)) / Size));

			Vec2 Out = Vec2::Zero();
			for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
			{
				int32 Cx = 0;
				int32 Cy = 0;
				int32 Cz = 0;
				DilationCornerOffset(Corner, Cx, Cy, Cz);

				const double Wx = Cx ? Tx : 1.0 - Tx;
				const double Wy = Cy ? Ty : 1.0 - Ty;
				const double Wz = Cz ? Tz : 1.0 - Tz;
				Out += (Wx * Wy * Wz) * Evaluate(CellRoot(Cell, Corner));
			}

			return Out;
		}

		void SplitMixedCells()
		{
			const int32 CellCount = static_cast<int32>(Cells.size());
			const double FineSize = DilationCellSize(Settings.RootSize, MaxDepth);

			// A cell stands on one side of a slit: for a grown cell the side its lineage leaf's field, as it now
			// stands, continues to at the cell's centre; for a source cell the side its solver-pinned corners
			// hold. A corner of ours holding the other side's uv is shared with a cell across the slit; this
			// cell gets its own corner there, pinned on its side, the decoupling a cut face gives the source
			// lattice. Solver-pinned corners are never split. The tolerance follows the cell's own spread so a
			// coarse cell over a steep uv gradient is left alone
			for (int32 Cell = 0; Cell < CellCount; ++Cell)
			{
				const FDilationCell& C = Cells[Cell];
				const bool bSource = Cell < SourceCells;

				// A source cell's side is its pinned corners', or the surface nearest its centre when the solver
				// pinned none; a grown cell's is its lineage leaf's field continued to its centre
				Vec2 Reference = Vec2::Zero();
				double SourceTolerance = 0.0;
				if (bSource || C.Leaf == GDilationNone)
				{
					if (!CellSideGuess(Cell, Reference, SourceTolerance))
					{
						continue;
					}
				}
				else
				{
					const int32 Shift = MaxDepth - C.Depth;
					const double Half = 0.5 * static_cast<double>(1 << Shift);
					const Vec3 Center((C.X << Shift) + Half, (C.Y << Shift) + Half, (C.Z << Shift) + Half);
					Reference = EvalCellAt(C.Leaf, Center);
				}

				double Distance[GDilationCorners];
				double Sorted[GDilationCorners];
				for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
				{
					Distance[Corner] = (Evaluate(CellRoot(Cell, Corner)) - Reference).norm();
					Sorted[Corner] = Distance[Corner];
				}
				std::sort(Sorted, Sorted + GDilationCorners);
				const double Tolerance = std::max(GDilationSideFloor, GDilationSideSpread * Sorted[GDilationCorners / 2 - 1]);

				bool bSplit = false;
				for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
				{
					const int32 Root = CellRoot(Cell, Corner);
					if (Distance[Corner] <= Tolerance || (bSource && !DofTargeted[Root]))
					{
						continue;
					}

					int32 Px = 0;
					int32 Py = 0;
					int32 Pz = 0;
					CornerPosition(C, Corner, Px, Py, Pz);

					const double Reach = GDilationSplitReachCells * DilationCellSize(Settings.RootSize, C.Depth);
					int32 Tri = GDilationNone;
					Vec3 Bary = Vec3::Zero();
					if (!FootOnSide(In->Origin + Vec3(Px, Py, Pz) * FineSize, DofSheet[Root], Reference, Tolerance, Reach, Tri, Bary)
						|| (FootUv(Tri, Bary) - Reference).norm() > Tolerance)
					{
						continue;
					}

					const int32 Dof = AddDof(FootUv(Tri, Bary), GDilationRankPinned, C.Ring);
					DofTargeted[Dof] = 1;
					DofSheet[Dof] = DofSheet[Root];
					Cells[Cell].Dof[Corner] = Dof;
					++SplitCorners;
					bSplit = true;
				}

				SplitCells += bSplit ? 1 : 0;
			}
		}

		void RefreshDerived()
		{
			// A hanging corner reads its donor cell's face; after that cell's corners changed, read the new ones
			for (const FDilationDerived& Entry : Derived)
			{
				if (Entry.Cell == GDilationNone)
				{
					continue;
				}

				for (int32 i = 0; i < Entry.Count; ++i)
				{
					FDilationTerm& Term = Terms[Entry.First + i];
					if (Term.Corner != GDilationNone)
					{
						Term.Dof = CellRoot(Entry.Cell, Term.Corner);
					}
				}
			}
		}

		void CollectEdges(std::vector<FDilationEdge>& OutEdges)
		{
			// Each geometric edge once, however many cells share it; an edge's conductance is its length
			const int32 CellCount = static_cast<int32>(Cells.size());
			OutEdges.clear();
			OutEdges.reserve(static_cast<size_t>(CellCount) * 12);

			for (int32 Cell = 0; Cell < CellCount; ++Cell)
			{
				const double Weight = static_cast<double>(Size(Cells[Cell].Depth));

				for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
				{
					for (int32 Axis = 0; Axis < 3; ++Axis)
					{
						const int32 Bit = DilationAxisBit(Axis);
						if (Corner & Bit)
						{
							continue;
						}

						const int32 A = CellRoot(Cell, Corner);
						const int32 C = CellRoot(Cell, Corner | Bit);

						if (A == C || (DofRank[A] == GDilationRankPinned && DofRank[C] == GDilationRankPinned))
						{
							continue;
						}

						FDilationEdge Edge;
						Edge.A = std::min(A, C);
						Edge.C = std::max(A, C);
						Edge.Weight = Weight;
						OutEdges.push_back(Edge);
					}
				}
			}

			std::sort(OutEdges.begin(), OutEdges.end(), [](const FDilationEdge& L, const FDilationEdge& R)
			{
				return L.A != R.A ? L.A < R.A : L.C < R.C;
			});
			OutEdges.erase(std::unique(OutEdges.begin(), OutEdges.end(), [](const FDilationEdge& L, const FDilationEdge& R)
			{
				return L.A == R.A && L.C == R.C;
			}), OutEdges.end());
		}

		void AssembleDirichlet(const std::vector<FDilationEdge>& Edges, std::vector<Trip>& OutTriplets, MatX& OutRhs)
		{
			std::vector<FDilationTerm> Form;
			for (const FDilationEdge& Edge : Edges)
			{
				Form.clear();
				Vec2 Constant = Vec2::Zero();
				AppendForm(Edge.A, 1.0, Form, Constant);
				AppendForm(Edge.C, -1.0, Form, Constant);

				for (const FDilationTerm& Row : Form)
				{
					for (const FDilationTerm& Col : Form)
					{
						OutTriplets.push_back(Trip(Row.Dof, Col.Dof, Edge.Weight * Row.Weight * Col.Weight));
					}

					OutRhs.row(Row.Dof) -= (Edge.Weight * Row.Weight) * Constant.transpose();
				}
			}
		}

		bool RunSolver(const std::vector<Trip>& Triplets, const MatX& Rhs, MatX& InOutGuess)
		{
			const int32 NumUnknown = static_cast<int32>(InOutGuess.rows());
			SpMat M(NumUnknown, NumUnknown);
			M.setFromTriplets(Triplets.begin(), Triplets.end());

			Eigen::ConjugateGradient<SpMat, Eigen::Lower | Eigen::Upper, Eigen::DiagonalPreconditioner<double>> Solver;
			Solver.setTolerance(GDilationSolveTolerance);
			Solver.setMaxIterations(GDilationSolveMaxIterations);
			Solver.compute(M);

			const MatX Solved = Solver.solveWithGuess(Rhs, InOutGuess);
			SolveIterations += static_cast<int32>(Solver.iterations());
			if (Solver.info() != Eigen::Success)
			{
				return false;
			}

			InOutGuess = Solved;

			return true;
		}

		void Solve()
		{
			const int32 DofCount = static_cast<int32>(DofValue.size());
			const int32 CellCount = static_cast<int32>(Cells.size());

			const double PullStart = FPlatformTime::Seconds();
			PinToSurface();

			// Splitting a cell moves the corners its hanging neighbours read, and a neighbour made mixed by that
			// may need a split of its own; the passes end when a pass splits nothing
			for (int32 Pass = 0; Pass < GDilationSplitPasses; ++Pass)
			{
				const int32 Before = SplitCorners;
				SplitMixedCells();
				RefreshDerived();
				if (SplitCorners == Before)
				{
					break;
				}
			}
			PullMs = (FPlatformTime::Seconds() - PullStart) * GDilationMsPerSecond;

			// What the surface left without a foot takes the harmonic fill between its pinned neighbours
			Unknown.assign(DofCount, GDilationNone);
			UnknownDof.clear();

			for (int32 Cell = 0; Cell < CellCount; ++Cell)
			{
				for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
				{
					CollectUnknown(Cells[Cell].Dof[Corner]);
				}
			}

			const int32 NumUnknown = static_cast<int32>(UnknownDof.size());
			if (NumUnknown == 0)
			{
				return;
			}

			std::vector<FDilationEdge> Edges;
			CollectEdges(Edges);

			std::vector<Trip> Triplets;
			Triplets.reserve(Edges.size() * 4);
			MatX Rhs = MatX::Zero(NumUnknown, 2);
			AssembleDirichlet(Edges, Triplets, Rhs);

			MatX Guess(NumUnknown, 2);
			for (int32 u = 0; u < NumUnknown; ++u)
			{
				Guess.row(u) = DofValue[UnknownDof[u]].transpose();
			}

			const double SolveStart = FPlatformTime::Seconds();
			bSolved = RunSolver(Triplets, Rhs, Guess);
			SolveMs = (FPlatformTime::Seconds() - SolveStart) * GDilationMsPerSecond;
			if (!bSolved)
			{
				return;
			}

			for (int32 u = 0; u < NumUnknown; ++u)
			{
				DofValue[UnknownDof[u]] = Guess.row(u).transpose();
			}
		}

		int32 SlotKindOf(int32 Dof)
		{
			const int32 Root = Find(Dof);

			switch (DofRank[Root])
			{
			case GDilationRankDerived:
				return GDilationSlotDerived;
			case GDilationRankFree:
				return GDilationSlotHarmonic;
			default:
				if (DofTargeted[Root])
				{
					return Dof < SourceSlots ? GDilationSlotFilled : GDilationSlotSurface;
				}
				return Dof < SourceSlots ? GDilationSlotSource : GDilationSlotInherited;
			}
		}

		FDilationField Emit()
		{
			const int32 LeafCount = static_cast<int32>(In->LeafDepth.size());
			const int32 DofCount = static_cast<int32>(DofValue.size());
			const int32 CellCount = static_cast<int32>(Cells.size());

			std::vector<int32> Row(DofCount, GDilationNone);
			int32 OutSlots = SourceSlots;

			for (int32 Dof = 0; Dof < SourceSlots; ++Dof)
			{
				Row[Dof] = Dof;
			}

			for (int32 Cell = SourceCells; Cell < CellCount; ++Cell)
			{
				for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
				{
					const int32 Root = CellRoot(Cell, Corner);
					if (Row[Root] == GDilationNone)
					{
						Row[Root] = OutSlots++;
					}
				}
			}

			FDilationField Out;
			Out.RefusedCut = RefusedCut;
			Out.RefusedUnrelated = RefusedUnrelated;
			Out.Origin = In->Origin;
			Out.RootShift = In->RootShift;
			Out.LeafDepth.resize(LeafCount + GrownCells);
			Out.LeafI.resize(LeafCount + GrownCells, 3);
			Out.LeafCorner.resize(LeafCount + GrownCells, GDilationCorners);
			Out.CornerValues.resize(OutSlots, 2);
			Out.LeafSource.resize(LeafCount + GrownCells);
			Out.LeafRing = VecXi::Zero(LeafCount + GrownCells);
			Out.SlotKind.resize(OutSlots, GDilationSlotSource);

			Out.LeafDepth.head(LeafCount) = In->LeafDepth;
			Out.LeafI.topRows(LeafCount) = In->LeafI;
			Out.LeafCorner.topRows(LeafCount) = In->LeafCorner;
			Out.CornerValues.topRows(SourceSlots) = In->CornerValues;

			for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
			{
				Out.LeafSource[Leaf] = In->LeafSource.empty() ? Leaf : In->LeafSource[Leaf];
			}

			for (int32 Dof = 0; Dof < DofCount; ++Dof)
			{
				if (Row[Dof] != GDilationNone)
				{
					Out.SlotKind[Row[Dof]] = SlotKindOf(Dof);
				}
			}

			for (int32 Cell = SourceCells; Cell < CellCount; ++Cell)
			{
				const int32 Leaf = LeafCount + (Cell - SourceCells);

				Out.LeafDepth(Leaf) = Cells[Cell].Depth;
				Out.LeafI(Leaf, 0) = Cells[Cell].X;
				Out.LeafI(Leaf, 1) = Cells[Cell].Y;
				Out.LeafI(Leaf, 2) = Cells[Cell].Z;
				Out.LeafRing(Leaf) = Cells[Cell].RingIndex;
				Out.LeafSource[Leaf] = Cells[Cell].Leaf >= 0 ? Out.LeafSource[Cells[Cell].Leaf] : Leaf;

				for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
				{
					Out.LeafCorner(Leaf, Corner) = Row[CellRoot(Cell, Corner)];
				}
			}

			for (int32 Dof = SourceSlots; Dof < DofCount; ++Dof)
			{
				if (Row[Dof] != GDilationNone)
				{
					Out.CornerValues.row(Row[Dof]) = Evaluate(Dof).transpose();
				}
			}

			// Source slots the solver left undetermined were unknowns of the fill, whether the surface pinned them
			// or the harmonic fill took them; the determined ones stay exactly as they came
			for (int32 Dof = 0; Dof < SourceSlots; ++Dof)
			{
				const bool bDetermined = In->SlotDetermined.empty() || In->SlotDetermined[Dof] != 0;
				if (!bDetermined)
				{
					Out.CornerValues.row(Dof) = Evaluate(Dof).transpose();
				}
			}

			return Out;
		}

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

	inline FDilationField DilateField(const FDilationField& In, const FDilationSettings& Settings)
	{
		const int32 LeafCount = static_cast<int32>(In.LeafDepth.size());
		const int32 SourceSlots = static_cast<int32>(In.CornerValues.rows());

		if (LeafCount == 0 || SourceSlots == 0 || In.LeafI.rows() != LeafCount || In.LeafCorner.rows() != LeafCount)
		{
			return In;
		}

		const bool bAllDetermined = In.SlotDetermined.empty();
		int32 Undetermined = 0;
		for (int32 Slot = 0; Slot < SourceSlots && !bAllDetermined; ++Slot)
		{
			Undetermined += In.SlotDetermined[Slot] ? 0 : 1;
		}

		if (Settings.Distance <= 0.0 && (Undetermined == 0 || !Settings.bFillUndetermined))
		{
			return In;
		}

		FTriBVH Bvh;
		Bvh.Build(In.SurfaceV, In.SurfaceF);

		FDilationBuilder B;
		B.In = &In;
		B.Bvh = &Bvh;
		B.Settings = Settings;
		B.SourceSlots = SourceSlots;

		for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
		{
			B.MaxDepth = std::max(B.MaxDepth, In.LeafDepth(Leaf));
		}

		if (B.MaxDepth >= GDilationKeyBits)
		{
			return In;
		}

		// A slot the solver never determined is an unknown of the fill, not data
		B.DofValue.reserve(static_cast<size_t>(SourceSlots) * 2);
		for (int32 Slot = 0; Slot < SourceSlots; ++Slot)
		{
			const bool bDetermined = bAllDetermined || In.SlotDetermined[Slot] != 0;
			B.AddDof(In.CornerValues.row(Slot).transpose(), bDetermined ? GDilationRankPinned : GDilationRankFree, 0);
		}

		B.AddSources();
		B.FuseCoincidentPinned();
		B.BuildSheets();
		B.AssignLeafSheets();
		double MarkMs = 0.0;
		double GrowMs = 0.0;
		if (Settings.Distance > 0.0)
		{
			const double MarkStart = FPlatformTime::Seconds();
			B.MarkRegion();
			const double GrowStart = FPlatformTime::Seconds();
			B.Grow();
			GrowMs = (FPlatformTime::Seconds() - GrowStart) * GDilationMsPerSecond;
			MarkMs = (GrowStart - MarkStart) * GDilationMsPerSecond;
		}

		if (B.GrownCells == 0 && Undetermined == 0)
		{
			return In;
		}

		B.Solve();

		FDilationField Out = B.Emit();
		Out.Undetermined = Undetermined;
		Out.PullTargets = B.PullTargets;
		Out.Unknowns = B.Unknowns;
		Out.Sheets = B.SheetCount;
		Out.SplitCells = B.SplitCells;
		Out.SplitCorners = B.SplitCorners;
		Out.SolveIterations = B.SolveIterations;
		Out.MarkMs = MarkMs;
		Out.GrowMs = GrowMs;
		Out.SolveMs = B.SolveMs;
		Out.PullMs = B.PullMs;

		return Out;
	}
}
