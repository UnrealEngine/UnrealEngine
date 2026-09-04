// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <Eigen/IterativeLinearSolvers>

#include <algorithm>
#include <unordered_map>
#include <vector>

namespace JOULE
{
	static constexpr int32 GDilationKeyBits = 21;
	static constexpr int32 GDilationCorners = 8;
	static constexpr int32 GDilationFaces = 6;
	static constexpr int32 GDilationNone = -1;
	static constexpr int32 GDilationVacant = -1;
	static constexpr int32 GDilationQueued = -2;
	static constexpr double GDilationSolveTolerance = 1e-12;
	static constexpr int32 GDilationSolveMaxIterations = 20000;

	struct FDilationSettings
	{
		/** Cells of growth past the occupied region (Chebyshev, at the finest leaf depth); from a distance via DilationRadiusForDistance */
		int32 MaxRadius = 1;

		/** UV distance under which two pinned corners at one position are one corner; a few material cache texels */
		double AgreeUV = 0.01;

		/** Cells the flatten may produce before growth is skipped: exponential in the depth spread, one deep leaf inflates the whole field */
		int64 MaxFlattenCells = 250000;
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
	};

	inline int32 DilationRadiusForDistance(const FDilationField& In, double Scale, int32 Res, double Distance)
	{
		const int32 LeafCount = static_cast<int32>(In.LeafDepth.size());

		if (Distance <= 0.0 || Scale <= 0.0 || Res <= 0 || LeafCount == 0)
		{
			return 0;
		}

		int32 MaxDepth = 0;
		for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
		{
			MaxDepth = std::max(MaxDepth, In.LeafDepth(Leaf));
		}

		const double CellsPerAxis = static_cast<double>(static_cast<int64>(1) << MaxDepth);
		const double CellSize = static_cast<double>(Res) / (Scale * CellsPerAxis);

		return static_cast<int32>(std::ceil(Distance / CellSize));
	}

	inline int64 DilationFlattenCellCount(const FDilationField& In)
	{
		const int32 LeafCount = static_cast<int32>(In.LeafDepth.size());

		int32 MaxDepth = 0;
		for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
		{
			MaxDepth = std::max(MaxDepth, In.LeafDepth(Leaf));
		}

		int64 Cells = 0;
		for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
		{
			const int32 Levels = MaxDepth - In.LeafDepth(Leaf);
			if (Levels > 20)
			{
				// Past counting, and any budget worth having is long gone
				return static_cast<int64>(1) << 62;
			}

			Cells += static_cast<int64>(1) << (3 * Levels);
		}

		return Cells;
	}

	inline int64 DilationKey(int32 X, int32 Y, int32 Z)
	{
		const int64 Mask = (static_cast<int64>(1) << GDilationKeyBits) - 1;

		return (static_cast<int64>(X) & Mask)
			| ((static_cast<int64>(Y) & Mask) << GDilationKeyBits)
			| ((static_cast<int64>(Z) & Mask) << (2 * GDilationKeyBits));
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
		/** Cell coordinate at the finest leaf depth */
		int32 X = 0;

		/** Cell coordinate at the finest leaf depth */
		int32 Y = 0;

		/** Cell coordinate at the finest leaf depth */
		int32 Z = 0;

		/** Face-adjacency distance from the occupied region, zero for sources */
		int32 Ring = 0;

		/** Dof per corner, GDilationNone until assigned */
		int32 Dof[GDilationCorners] = {
			GDilationNone, GDilationNone, GDilationNone, GDilationNone,
			GDilationNone, GDilationNone, GDilationNone, GDilationNone
		};
	};

	struct FDilationSite
	{
		/** Chebyshev distance from the occupied region */
		int32 Chebyshev = 0;

		/** Index into Cells, or GDilationVacant / GDilationQueued */
		int32 Cell = GDilationVacant;
	};

	/** Vec2 is fixed size vectorizable, so its containers carry the aligned allocator like Mat38Vec does */
	using FDilationValues = std::vector<Vec2, Eigen::aligned_allocator<Vec2>>;

	struct FDilationBuilder
	{
		int32 AddDof(const Vec2& Value, bool bPinned, int32 Ring)
		{
			const int32 Dof = static_cast<int32>(DofValue.size());

			DofValue.push_back(Value);
			bDofPinned.push_back(bPinned ? 1 : 0);
			DofRing.push_back(Ring);
			DofParent.push_back(Dof);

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

		bool Union(int32 A, int32 B)
		{
			A = Find(A);
			B = Find(B);

			if (A == B)
			{
				return false;
			}

			// The older class keeps the root, so a class's ring is its root's ring and an original slot
			// outranks the anchors and grown corners that join it
			const bool bAOlder = DofRing[A] < DofRing[B] || (DofRing[A] == DofRing[B] && A < B);
			if (bAOlder)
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

		Vec2 EvalLeaf(int32 Leaf, int32 X, int32 Y, int32 Z) const
		{
			const int32 Shift = MaxDepth - In->LeafDepth(Leaf);
			const double Size = static_cast<double>(1 << Shift);

			const double Tx = (X - static_cast<double>(In->LeafI(Leaf, 0) << Shift)) / Size;
			const double Ty = (Y - static_cast<double>(In->LeafI(Leaf, 1) << Shift)) / Size;
			const double Tz = (Z - static_cast<double>(In->LeafI(Leaf, 2) << Shift)) / Size;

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

		void FlattenLeaves()
		{
			const int32 LeafCount = static_cast<int32>(In->LeafDepth.size());
			std::unordered_map<int64, int32> LeafAnchors;

			for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
			{
				const int32 Shift = MaxDepth - In->LeafDepth(Leaf);
				const int32 Size = 1 << Shift;

				const int32 Ox = In->LeafI(Leaf, 0) << Shift;
				const int32 Oy = In->LeafI(Leaf, 1) << Shift;
				const int32 Oz = In->LeafI(Leaf, 2) << Shift;

				LeafAnchors.clear();

				for (int32 Dx = 0; Dx < Size; ++Dx)
				{
					for (int32 Dy = 0; Dy < Size; ++Dy)
					{
						for (int32 Dz = 0; Dz < Size; ++Dz)
						{
							const int32 X = Ox + Dx;
							const int32 Y = Oy + Dy;
							const int32 Z = Oz + Dz;
							const int64 Key = DilationKey(X, Y, Z);

							if (Sites.find(Key) != Sites.end())
							{
								continue;
							}

							FDilationCell Cell;
							Cell.X = X;
							Cell.Y = Y;
							Cell.Z = Z;

							for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
							{
								int32 Cx = 0;
								int32 Cy = 0;
								int32 Cz = 0;
								DilationCornerOffset(Corner, Cx, Cy, Cz);

								const int32 Px = X + Cx;
								const int32 Py = Y + Cy;
								const int32 Pz = Z + Cz;

								const bool bOnCornerX = (Px == Ox) || (Px == Ox + Size);
								const bool bOnCornerY = (Py == Oy) || (Py == Oy + Size);
								const bool bOnCornerZ = (Pz == Oz) || (Pz == Oz + Size);

								if (bOnCornerX && bOnCornerY && bOnCornerZ)
								{
									const int32 LeafCorner = ((Px == Ox) ? 0 : 4) + ((Py == Oy) ? 0 : 2) + ((Pz == Oz) ? 0 : 1);
									Cell.Dof[Corner] = In->LeafCorner(Leaf, LeafCorner);
									continue;
								}

								const int64 AnchorKey = DilationKey(Px, Py, Pz);
								const auto It = LeafAnchors.find(AnchorKey);
								if (It != LeafAnchors.end())
								{
									Cell.Dof[Corner] = It->second;
									continue;
								}

								const int32 Dof = AddDof(EvalLeaf(Leaf, Px, Py, Pz), /*bPinned*/ true, 0);
								LeafAnchors.emplace(AnchorKey, Dof);
								Cell.Dof[Corner] = Dof;
							}

							FDilationSite Site;
							Site.Chebyshev = 0;
							Site.Cell = static_cast<int32>(Cells.size());

							Sites.emplace(Key, Site);
							Cells.push_back(Cell);
						}
					}
				}
			}

			SourceCells = static_cast<int32>(Cells.size());
		}

		void FuseCoincidentPinned()
		{
			std::unordered_map<int64, std::vector<int32>> AtPosition;
			const double Agree2 = Settings.AgreeUV * Settings.AgreeUV;

			for (int32 Cell = 0; Cell < SourceCells; ++Cell)
			{
				const FDilationCell& C = Cells[Cell];

				for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
				{
					int32 Cx = 0;
					int32 Cy = 0;
					int32 Cz = 0;
					DilationCornerOffset(Corner, Cx, Cy, Cz);

					std::vector<int32>& Here = AtPosition[DilationKey(C.X + Cx, C.Y + Cy, C.Z + Cz)];
					if (std::find(Here.begin(), Here.end(), C.Dof[Corner]) == Here.end())
					{
						Here.push_back(C.Dof[Corner]);
					}
				}
			}

			for (const auto& Entry : AtPosition)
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

		void MarkRegion()
		{
			const int32 GridSize = 1 << MaxDepth;

			std::vector<int64> Frontier;
			std::vector<int64> Next;
			Frontier.reserve(SourceCells);

			for (int32 Cell = 0; Cell < SourceCells; ++Cell)
			{
				Frontier.push_back(DilationKey(Cells[Cell].X, Cells[Cell].Y, Cells[Cell].Z));
			}

			for (int32 Dist = 1; Dist <= Settings.MaxRadius && !Frontier.empty(); ++Dist)
			{
				Next.clear();

				for (const int64 Key : Frontier)
				{
					const int32 Cx = static_cast<int32>(Key & ((static_cast<int64>(1) << GDilationKeyBits) - 1));
					const int32 Cy = static_cast<int32>((Key >> GDilationKeyBits) & ((static_cast<int64>(1) << GDilationKeyBits) - 1));
					const int32 Cz = static_cast<int32>((Key >> (2 * GDilationKeyBits)) & ((static_cast<int64>(1) << GDilationKeyBits) - 1));

					for (int32 Dx = -1; Dx <= 1; ++Dx)
					{
						for (int32 Dy = -1; Dy <= 1; ++Dy)
						{
							for (int32 Dz = -1; Dz <= 1; ++Dz)
							{
								const int32 Nx = Cx + Dx;
								const int32 Ny = Cy + Dy;
								const int32 Nz = Cz + Dz;

								if (Nx < 0 || Ny < 0 || Nz < 0 || Nx >= GridSize || Ny >= GridSize || Nz >= GridSize)
								{
									continue;
								}

								const int64 NKey = DilationKey(Nx, Ny, Nz);
								if (Sites.find(NKey) != Sites.end())
								{
									continue;
								}

								FDilationSite Site;
								Site.Chebyshev = Dist;
								Site.Cell = GDilationVacant;

								Sites.emplace(NKey, Site);
								Next.push_back(NKey);
							}
						}
					}
				}

				Frontier.swap(Next);
			}
		}

		void InheritFace(int32 Cell, int32 Face, int32 Parent, bool& bHasParent)
		{
			int32 Axis = 0;
			int32 Sign = 0;
			DilationFace(Face, Axis, Sign);
			const int32 Bit = DilationAxisBit(Axis);

			int32 Agree = 0;
			int32 Disagree = 0;
			int32 Donation[GDilationCorners / 2];
			int32 Ours[GDilationCorners / 2];
			int32 Count = 0;

			for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
			{
				const bool bOnFace = ((Corner & Bit) != 0) == (Sign > 0);
				if (!bOnFace)
				{
					continue;
				}

				Ours[Count] = Corner;
				Donation[Count] = CellRoot(Parent, Corner ^ Bit);

				const int32 Current = Cells[Cell].Dof[Corner];
				if (Current != GDilationNone)
				{
					if (Find(Current) == Donation[Count])
					{
						++Agree;
					}
					else
					{
						++Disagree;
					}
				}

				++Count;
			}

			if (Disagree > 0)
			{
				return;
			}

			if (Agree == 0 && bHasParent)
			{
				return;
			}

			for (int32 i = 0; i < Count; ++i)
			{
				Cells[Cell].Dof[Ours[i]] = Donation[i];
			}

			bHasParent = true;
		}

		bool CoupleSiblings(int32 A, int32 B, int32 Axis, int32 Ring)
		{
			const int32 Bit = DilationAxisBit(Axis);

			int32 Agree = 0;
			int32 Disagree = 0;

			for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
			{
				if ((Corner & Bit) == 0)
				{
					continue;
				}

				const int32 Ra = CellRoot(A, Corner);
				const int32 Rb = CellRoot(B, Corner ^ Bit);

				if (Ra == Rb)
				{
					if (DofRing[Ra] < Ring)
					{
						++Agree;
					}
				}
				else if (DofRing[Ra] < Ring && DofRing[Rb] < Ring)
				{
					++Disagree;
				}
			}

			if (Agree == 0 || Disagree > 0)
			{
				return false;
			}

			bool bChanged = false;
			for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
			{
				if ((Corner & Bit) != 0)
				{
					bChanged |= Union(Cells[A].Dof[Corner], Cells[B].Dof[Corner ^ Bit]);
				}
			}

			return bChanged;
		}

		int32 NeighbourCell(const FDilationCell& C, int32 Axis, int32 Sign) const
		{
			const int32 Nx = C.X + (Axis == 0 ? Sign : 0);
			const int32 Ny = C.Y + (Axis == 1 ? Sign : 0);
			const int32 Nz = C.Z + (Axis == 2 ? Sign : 0);

			const auto It = Sites.find(DilationKey(Nx, Ny, Nz));
			return (It == Sites.end()) ? GDilationVacant : It->second.Cell;
		}

		void GrowRings()
		{
			std::vector<int32> Frontier;
			std::vector<int64> Candidates;
			std::vector<int32> RingCells;

			for (int32 Cell = 0; Cell < SourceCells; ++Cell)
			{
				Frontier.push_back(Cell);
			}

			for (int32 Ring = 1; !Frontier.empty(); ++Ring)
			{
				Candidates.clear();

				for (const int32 Cell : Frontier)
				{
					for (int32 Face = 0; Face < GDilationFaces; ++Face)
					{
						int32 Axis = 0;
						int32 Sign = 0;
						DilationFace(Face, Axis, Sign);

						const FDilationCell& C = Cells[Cell];
						const int64 Key = DilationKey(C.X + (Axis == 0 ? Sign : 0), C.Y + (Axis == 1 ? Sign : 0), C.Z + (Axis == 2 ? Sign : 0));

						const auto It = Sites.find(Key);
						if (It != Sites.end() && It->second.Cell == GDilationVacant)
						{
							It->second.Cell = GDilationQueued;
							Candidates.push_back(Key);
						}
					}
				}

				if (Candidates.empty())
				{
					break;
				}

				// Key order is Z-major, so which parent a contested cell takes is a property of the
				// geometry rather than of the order the frontier happened to be stored in
				std::sort(Candidates.begin(), Candidates.end());
				RingCells.clear();

				for (const int64 Key : Candidates)
				{
					FDilationCell Cell;
					Cell.X = static_cast<int32>(Key & ((static_cast<int64>(1) << GDilationKeyBits) - 1));
					Cell.Y = static_cast<int32>((Key >> GDilationKeyBits) & ((static_cast<int64>(1) << GDilationKeyBits) - 1));
					Cell.Z = static_cast<int32>((Key >> (2 * GDilationKeyBits)) & ((static_cast<int64>(1) << GDilationKeyBits) - 1));
					Cell.Ring = Ring;

					const int32 Index = static_cast<int32>(Cells.size());
					Cells.push_back(Cell);
					Sites[Key].Cell = Index;

					bool bHasParent = false;
					for (int32 Face = 0; Face < GDilationFaces; ++Face)
					{
						int32 Axis = 0;
						int32 Sign = 0;
						DilationFace(Face, Axis, Sign);

						const int32 Parent = NeighbourCell(Cells[Index], Axis, Sign);
						if (Parent >= 0 && Cells[Parent].Ring < Ring)
						{
							InheritFace(Index, Face, Parent, bHasParent);
						}
					}

					// Fresh corners start from the mean of what was inherited: only a seed for the solve,
					// and the value they keep if the factorization fails
					Vec2 Seed = Vec2::Zero();
					int32 Inherited = 0;
					for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
					{
						if (Cells[Index].Dof[Corner] != GDilationNone)
						{
							Seed += DofValue[CellRoot(Index, Corner)];
							++Inherited;
						}
					}
					if (Inherited > 0)
					{
						Seed /= static_cast<double>(Inherited);
					}

					for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
					{
						if (Cells[Index].Dof[Corner] == GDilationNone)
						{
							Cells[Index].Dof[Corner] = AddDof(Seed, /*bPinned*/ false, Ring);
						}
					}

					RingCells.push_back(Index);
				}

				bool bChanged = true;
				while (bChanged)
				{
					bChanged = false;

					for (const int32 Cell : RingCells)
					{
						for (int32 Axis = 0; Axis < 3; ++Axis)
						{
							const int32 Sibling = NeighbourCell(Cells[Cell], Axis, 1);
							if (Sibling >= 0 && Cells[Sibling].Ring == Ring)
							{
								bChanged |= CoupleSiblings(Cell, Sibling, Axis, Ring);
							}
						}
					}
				}

				Frontier.swap(RingCells);
			}

			GrownCells = static_cast<int32>(Cells.size()) - SourceCells;
		}

		void Solve()
		{
			const int32 DofCount = static_cast<int32>(DofValue.size());

			std::vector<int32> Unknown(DofCount, GDilationNone);
			std::vector<int32> UnknownDof;

			for (int32 Cell = SourceCells; Cell < static_cast<int32>(Cells.size()); ++Cell)
			{
				for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
				{
					const int32 Root = CellRoot(Cell, Corner);
					if (!bDofPinned[Root] && Unknown[Root] == GDilationNone)
					{
						Unknown[Root] = static_cast<int32>(UnknownDof.size());
						UnknownDof.push_back(Root);
					}
				}
			}

			const int32 NumUnknown = static_cast<int32>(UnknownDof.size());
			if (NumUnknown == 0)
			{
				return;
			}

			// Each geometric edge once, however many cells share it: pairs are packed, sorted and uniqued
			std::vector<int64> Edges;
			Edges.reserve(static_cast<size_t>(Cells.size() - SourceCells) * 12);

			for (int32 Cell = SourceCells; Cell < static_cast<int32>(Cells.size()); ++Cell)
			{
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

						if (A == C || (bDofPinned[A] && bDofPinned[C]))
						{
							continue;
						}

						Edges.push_back((static_cast<int64>(std::min(A, C)) << 32) | static_cast<int64>(std::max(A, C)));
					}
				}
			}

			std::sort(Edges.begin(), Edges.end());
			Edges.erase(std::unique(Edges.begin(), Edges.end()), Edges.end());

			std::vector<Trip> Triplets;
			Triplets.reserve(Edges.size() * 4);
			MatX Rhs = MatX::Zero(NumUnknown, 2);

			for (const int64 Edge : Edges)
			{
				const int32 A = static_cast<int32>(Edge >> 32);
				const int32 C = static_cast<int32>(Edge & 0xFFFFFFFF);
				const int32 Ua = Unknown[A];
				const int32 Uc = Unknown[C];

				if (Ua != GDilationNone)
				{
					Triplets.push_back(Trip(Ua, Ua, 1.0));
				}
				if (Uc != GDilationNone)
				{
					Triplets.push_back(Trip(Uc, Uc, 1.0));
				}

				if (Ua != GDilationNone && Uc != GDilationNone)
				{
					Triplets.push_back(Trip(Ua, Uc, -1.0));
					Triplets.push_back(Trip(Uc, Ua, -1.0));
				}
				else if (Ua != GDilationNone)
				{
					Rhs.row(Ua) += DofValue[C].transpose();
				}
				else
				{
					Rhs.row(Uc) += DofValue[A].transpose();
				}
			}

			SpMat M(NumUnknown, NumUnknown);
			M.setFromTriplets(Triplets.begin(), Triplets.end());

			MatX Guess(NumUnknown, 2);
			for (int32 u = 0; u < NumUnknown; ++u)
			{
				Guess.row(u) = DofValue[UnknownDof[u]].transpose();
			}

			Eigen::ConjugateGradient<SpMat, Eigen::Lower | Eigen::Upper, Eigen::DiagonalPreconditioner<double>> Solver;
			Solver.setTolerance(GDilationSolveTolerance);
			Solver.setMaxIterations(GDilationSolveMaxIterations);
			Solver.compute(M);

			const MatX Solved = Solver.solveWithGuess(Rhs, Guess);
			if (Solver.info() != Eigen::Success)
			{
				return;
			}

			for (int32 u = 0; u < NumUnknown; ++u)
			{
				DofValue[UnknownDof[u]] = Solved.row(u).transpose();
			}
		}

		FDilationField Emit()
		{
			const int32 LeafCount = static_cast<int32>(In->LeafDepth.size());
			const int32 DofCount = static_cast<int32>(DofValue.size());

			std::vector<int32> Row(DofCount, GDilationNone);
			int32 OutSlots = SourceSlots;

			for (int32 Dof = 0; Dof < SourceSlots; ++Dof)
			{
				Row[Dof] = Dof;
			}

			for (int32 Cell = SourceCells; Cell < static_cast<int32>(Cells.size()); ++Cell)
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
			Out.LeafDepth.resize(LeafCount + GrownCells);
			Out.LeafI.resize(LeafCount + GrownCells, 3);
			Out.LeafCorner.resize(LeafCount + GrownCells, GDilationCorners);
			Out.CornerValues.resize(OutSlots, 2);

			Out.LeafDepth.head(LeafCount) = In->LeafDepth;
			Out.LeafI.topRows(LeafCount) = In->LeafI;
			Out.LeafCorner.topRows(LeafCount) = In->LeafCorner;
			Out.CornerValues.topRows(SourceSlots) = In->CornerValues;

			for (int32 Cell = SourceCells; Cell < static_cast<int32>(Cells.size()); ++Cell)
			{
				const int32 Leaf = LeafCount + (Cell - SourceCells);

				Out.LeafDepth(Leaf) = MaxDepth;
				Out.LeafI(Leaf, 0) = Cells[Cell].X;
				Out.LeafI(Leaf, 1) = Cells[Cell].Y;
				Out.LeafI(Leaf, 2) = Cells[Cell].Z;

				for (int32 Corner = 0; Corner < GDilationCorners; ++Corner)
				{
					Out.LeafCorner(Leaf, Corner) = Row[CellRoot(Cell, Corner)];
				}
			}

			for (int32 Dof = SourceSlots; Dof < DofCount; ++Dof)
			{
				if (Row[Dof] != GDilationNone)
				{
					Out.CornerValues(Row[Dof], 0) = DofValue[Dof].x();
					Out.CornerValues(Row[Dof], 1) = DofValue[Dof].y();
				}
			}

			return Out;
		}

		/** The field being grown */
		const FDilationField* In = nullptr;

		/** Growth settings */
		FDilationSettings Settings;

		/** Finest leaf depth; every cell lives at it */
		int32 MaxDepth = 0;

		/** Corner slots of the source field */
		int32 SourceSlots = 0;

		/** Cells the flatten produced, before any growth */
		int32 SourceCells = 0;

		/** Cells the rings added past the flattened source */
		int32 GrownCells = 0;

		/** Source cells first, then the grown rings */
		std::vector<FDilationCell> Cells;

		/** DilationKey -> site, for every position the growth has seen */
		std::unordered_map<int64, FDilationSite> Sites;

		/** Values per dof; the first SourceSlots are the original slots, in their own order */
		FDilationValues DofValue;

		/** Per dof: whether it is pinned to its value */
		std::vector<char> bDofPinned;

		/** Per dof: the ring it was created in, zero for sources */
		std::vector<int32> DofRing;

		/** Union-find over dofs; a root is always the oldest member, and among pinned members the lowest slot */
		std::vector<int32> DofParent;
	};

	inline FDilationField DilateField(const FDilationField& In, const FDilationSettings& Settings)
	{
		const int32 LeafCount = static_cast<int32>(In.LeafDepth.size());
		const int32 SourceSlots = static_cast<int32>(In.CornerValues.rows());

		if (LeafCount == 0 || SourceSlots == 0 || Settings.MaxRadius <= 0
			|| In.LeafI.rows() != LeafCount || In.LeafCorner.rows() != LeafCount)
		{
			return In;
		}

		FDilationBuilder B;
		B.In = &In;
		B.Settings = Settings;
		B.SourceSlots = SourceSlots;

		for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
		{
			B.MaxDepth = std::max(B.MaxDepth, In.LeafDepth(Leaf));
		}

		if (B.MaxDepth >= GDilationKeyBits || DilationFlattenCellCount(In) > Settings.MaxFlattenCells)
		{
			return In;
		}

		B.DofValue.reserve(static_cast<size_t>(SourceSlots) * 2);
		for (int32 Slot = 0; Slot < SourceSlots; ++Slot)
		{
			B.AddDof(In.CornerValues.row(Slot).transpose(), /*bPinned*/ true, 0);
		}

		B.FlattenLeaves();
		B.FuseCoincidentPinned();
		B.MarkRegion();
		B.GrowRings();

		if (B.GrownCells == 0)
		{
			return In;
		}

		B.Solve();

		return B.Emit();
	}
}
