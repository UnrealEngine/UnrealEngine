// Copyright Epic Games, Inc. All Rights Reserved.

#include "Solvers/BrushMultiGridSmoothing.h"

#include "Algo/Sort.h"
#include "Async/ParallelFor.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Misc/Zip.h"
#include "Operations/MeshClusterSimplifier.h"
#include "VectorUtil.h"

#include <atomic>

#ifndef EIGEN_MPL2_ONLY
#define EIGEN_MPL2_ONLY
#endif

PRAGMA_DEFAULT_VISIBILITY_START
THIRD_PARTY_INCLUDES_START
#include <Eigen/Sparse>
THIRD_PARTY_INCLUDES_END
PRAGMA_DEFAULT_VISIBILITY_END

namespace UE::Geometry::BrushMultiGridSmoothing
{

using FEigSparseMatrix = Eigen::SparseMatrix<double, Eigen::RowMajor>;
using FEigVectorXd = Eigen::VectorXd;

namespace
{
	// Struct holding the mapping and weights arrays for the brush ROI that is actually being solved for
	struct FActiveFineVerts
	{
		TArray<int32> VIDs;          // compact index -> mesh vertex ID
		TArray<int32> ToInputIdx;    // compact index -> index into the caller's ActiveVerts array
		TArray<float> Weights;       // compact index -> falloff weight (> 0)
		TArray<int32> VIDToCompact;  // mesh vertex ID -> compact index, or INDEX_NONE if not active
		TArray<FVector3d> LockDirs;  // compact index -> unit ray direction for a ray-locked solve; empty for a free 3D solve

		int32 Num() const { return VIDs.Num(); }
		bool IsLocked() const { return LockDirs.Num() == VIDs.Num() && VIDs.Num() > 0; }
	};

	// Workaround for platforms without C++20 std::atomic<double>::fetch_add; once all UE platforms
	// support it, this can collapse to a direct .fetch_add call.
	template<typename AtomicDoubleType = std::atomic<double>>
	static inline void AtomicDoubleFetchAdd(AtomicDoubleType& Value, double ToAdd)
	{
		constexpr bool bHasFetchAdd = requires(AtomicDoubleType& Atomic, double Addend) { Atomic.fetch_add(Addend); };
		if constexpr (bHasFetchAdd)
		{
			Value.fetch_add(ToAdd);
		}
		else
		{
			double Old = Value.load();
			while (!Value.compare_exchange_weak(Old, Old + ToAdd)) {}
		}
	}

	// =========================================================================================
	// Solver layer -- Gauss-Seidel relaxation + recursive V-cycle.
	// =========================================================================================

	// standard Gauss Seidel solve on an eigen sparse matrix
	void GaussSeidel(const FEigSparseMatrix& A, FEigVectorXd& X, const FEigVectorXd& B, int32 NumIters)
	{
		const int32 NumRows = static_cast<int32>(A.rows());
		for (int32 Iter = 0; Iter < NumIters; ++Iter)
		{
			for (int32 Row = 0; Row < NumRows; ++Row)
			{
				double Sum = B[Row];
				double Diag = 0.0;
				for (FEigSparseMatrix::InnerIterator It(A, Row); It; ++It)
				{
					const int32 Col = static_cast<int32>(It.col());
					if (Col == Row)
					{
						Diag = It.value();
					}
					else
					{
						Sum -= It.value() * X[Col];
					}
				}
				if (Diag != 0.0)
				{
					X[Row] = Sum / Diag;
				}
			}
		}
	}

	void VCycle(int32 LevelIdx, const TArray<FEigSparseMatrix>& Ls, const TArray<FEigSparseMatrix>& P,
		FEigVectorXd& X, const FEigVectorXd& B, int32 NumPreRelax, int32 NumPostRelax, int32 NumCoarseSolveIters)
	{
		if (LevelIdx == Ls.Num() - 1)
		{
			GaussSeidel(Ls[LevelIdx], X, B, NumCoarseSolveIters);
			return;
		}

		GaussSeidel(Ls[LevelIdx], X, B, NumPreRelax);

		FEigVectorXd Residual = B - Ls[LevelIdx] * X;
		FEigVectorXd CoarseResidual = P[LevelIdx].transpose() * Residual;
		FEigVectorXd CoarseError = FEigVectorXd::Zero(CoarseResidual.size());
		VCycle(LevelIdx + 1, Ls, P, CoarseError, CoarseResidual, NumPreRelax, NumPostRelax, NumCoarseSolveIters);
		X += P[LevelIdx] * CoarseError;

		GaussSeidel(Ls[LevelIdx], X, B, NumPostRelax);
	}

	// Builds the Galerkin coarse operator A_c = P^T * A * P -- the coarse-level system matrix used by
	// the V-cycle. P is the prolongation (coarse -> fine interpolation weights); A is the fine operator.
	//
	// Entry-wise:
	//     A_c(r, c) = sum over fine rows i, j of  P(i, r) * A(i, j) * P(j, c)
	//
	// Rather than form P^T and run two general sparse products, each coarse row is assembled directly
	// (see ForEachContribution below): for the fine rows i that prolong into it, walk the nonzeros j of
	// each A-row i, and scatter the weighted term onto the coarse columns that each j prolongs into.
	// This avoids the intermediate product matrix and lets the (independent) coarse rows run in parallel.
	void BuildGalerkinCoarse(const FEigSparseMatrix& A, const FEigSparseMatrix& P, FEigSparseMatrix& OutAc)
	{
		const int32 NumFine = (int32)P.rows();
		const int32 NumCoarse = (int32)P.cols();
		const int32* POuter = P.outerIndexPtr();
		const int32* PInner = P.innerIndexPtr();
		const double* PVals = P.valuePtr();
		const int32* AOuter = A.outerIndexPtr();
		const int32* AInner = A.innerIndexPtr();
		const double* AVals = A.valuePtr();

		// Transposed P adjacency: per coarse vert, its (fine row, weight) prolongation entries. Filled
		// serially in ascending fine order so each coarse row's accumulation order is fixed.
		const int32 NumPEntries = (int32)P.nonZeros();
		TArray<int32> TransposeStarts;
		TransposeStarts.SetNumZeroed(NumCoarse + 1);
		for (int32 Entry = 0; Entry < NumPEntries; ++Entry)
		{
			++TransposeStarts[PInner[Entry] + 1];
		}
		for (int32 CoarseRow = 0; CoarseRow < NumCoarse; ++CoarseRow)
		{
			TransposeStarts[CoarseRow + 1] += TransposeStarts[CoarseRow];
		}
		TArray<int32> TransposeFine;
		TArray<double> TransposeWeight;
		TransposeFine.SetNumUninitialized(NumPEntries);
		TransposeWeight.SetNumUninitialized(NumPEntries);
		{
			TArray<int32> Cursor(TransposeStarts.GetData(), NumCoarse);
			for (int32 FineRow = 0; FineRow < NumFine; ++FineRow)
			{
				for (int32 Entry = POuter[FineRow]; Entry < POuter[FineRow + 1]; ++Entry)
				{
					const int32 CoarseRow = PInner[Entry];
					TransposeFine[Cursor[CoarseRow]] = FineRow;
					TransposeWeight[Cursor[CoarseRow]] = PVals[Entry];
					++Cursor[CoarseRow];
				}
			}
		}

		// Enumerate every (coarse column, value) term of coarse row a -- the A_c(a, .) sum above -- over
		// each fine row i prolonging into row a (weight Wia), each nonzero j of A's row i, and each coarse
		// column that j prolongs into. The order is fixed (transpose lists built ascending above, A's
		// columns sorted), so each row's accumulation is bitwise-identical under any thread schedule.
		auto ForEachContribution = [&TransposeStarts, &TransposeFine, &TransposeWeight, AOuter, AInner, AVals, POuter, PInner, PVals](int32 CoarseRow, auto&& Visit)
		{
			for (int32 Slot = TransposeStarts[CoarseRow]; Slot < TransposeStarts[CoarseRow + 1]; ++Slot)
			{
				const int32 FineRow = TransposeFine[Slot];
				const double FineWeight = TransposeWeight[Slot];
				for (int32 Entry = AOuter[FineRow]; Entry < AOuter[FineRow + 1]; ++Entry)
				{
					const int32 FineCol = AInner[Entry];
					const double WeightedA = FineWeight * AVals[Entry];
					for (int32 ColEntry = POuter[FineCol]; ColEntry < POuter[FineCol + 1]; ++ColEntry)
					{
						Visit(PInner[ColEntry], WeightedA * PVals[ColEntry]);
					}
				}
			}
		};

		// Per-task dense accumulators, validity-marked by the row index so they never need clearing.
		struct FCoarseRowScratch
		{
			TArray<int32> LastRow;
			TArray<double> Vals;
			TArray<int32> Touched;
		};

		// Pass 1 (symbolic): count each coarse row's distinct columns -> CSR row sizes in AcOuter.
		OutAc.resize(NumCoarse, NumCoarse);
		int32* AcOuter = OutAc.outerIndexPtr();
		TArray<FCoarseRowScratch> CountScratch;
		ParallelForWithTaskContext(CountScratch, NumCoarse, [&ForEachContribution, AcOuter, NumCoarse](FCoarseRowScratch& Scratch, int32 CoarseRow)
		{
			if (Scratch.LastRow.Num() < NumCoarse)
			{
				Scratch.LastRow.Init(INDEX_NONE, NumCoarse);
			}
			int32 Count = 0;
			ForEachContribution(CoarseRow, [&Scratch, &Count, CoarseRow](int32 CoarseCol, double)
			{
				if (Scratch.LastRow[CoarseCol] != CoarseRow)
				{
					Scratch.LastRow[CoarseCol] = CoarseRow;
					++Count;
				}
			});
			AcOuter[CoarseRow + 1] = Count;
		});

		AcOuter[0] = 0;
		for (int32 CoarseRow = 0; CoarseRow < NumCoarse; ++CoarseRow)
		{
			AcOuter[CoarseRow + 1] += AcOuter[CoarseRow];
		}
		OutAc.resizeNonZeros(AcOuter[NumCoarse]);
		int32* AcInner = OutAc.innerIndexPtr();
		double* AcVals = OutAc.valuePtr();

		// Pass 2 (numeric): accumulate each row's values and emit them as a sorted CSR row.
		TArray<FCoarseRowScratch> FillScratch;
		ParallelForWithTaskContext(FillScratch, NumCoarse, [&ForEachContribution, AcOuter, AcInner, AcVals, NumCoarse](FCoarseRowScratch& Scratch, int32 CoarseRow)
		{
			if (Scratch.LastRow.Num() < NumCoarse)
			{
				Scratch.LastRow.Init(INDEX_NONE, NumCoarse);
				Scratch.Vals.SetNumZeroed(NumCoarse);
			}
			Scratch.Touched.Reset();
			ForEachContribution(CoarseRow, [&Scratch, CoarseRow](int32 CoarseCol, double Contribution)
			{
				if (Scratch.LastRow[CoarseCol] != CoarseRow)
				{
					Scratch.LastRow[CoarseCol] = CoarseRow;
					Scratch.Vals[CoarseCol] = Contribution;
					Scratch.Touched.Add(CoarseCol);
				}
				else
				{
					Scratch.Vals[CoarseCol] += Contribution;
				}
			});
			// Sorted inner indices, as Eigen requires.
			Scratch.Touched.Sort();
			int32 Cursor = AcOuter[CoarseRow];
			for (int32 CoarseCol : Scratch.Touched)
			{
				AcInner[Cursor] = CoarseCol;
				AcVals[Cursor] = Scratch.Vals[CoarseCol];
				++Cursor;
			}
		});
	}

	// Build the coarse-operator chain (Galerkin product A_c = P^T A P per level)
	void BuildMultiGridChain(const FEigSparseMatrix& L0, const TArray<FEigSparseMatrix>& P, TArray<FEigSparseMatrix>& OutLs)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(BrushMultiGrid::BuildMultiGridChain);
		OutLs.SetNum(P.Num() + 1);
		OutLs[0] = L0;
		for (int32 Level = 0; Level < P.Num(); ++Level)
		{
			BuildGalerkinCoarse(OutLs[Level], P[Level], OutLs[Level + 1]);
		}
	}

	// Build sparse L0 -- the weighted Laplacian + soft-anchor diagonal -- in the compacted index space of the positive-weight ROI.
	// Non-ROI neighbors fold into the per-channel RHS as fixed Dirichlet boundary values, as does the anchor pull.
	// Note the RHS is built to solve for displacements from the initial positions.
	void BuildCompactL0(
		const FDynamicMesh3& Mesh,
		const FActiveFineVerts& Active,
		const TArray<std::atomic<double>>& EdgeCotWeights,
		bool bUseCotanWeights,
		float LambdaScale,
		double LambdaFalloffExponent,
		FEigSparseMatrix& OutL0,
		TArray<FVector3d>& OutRhsTotal)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(BrushMultiGrid::BuildL0);
		const int32 NumActiveFine = Active.Num();
		OutRhsTotal.Init(FVector3d::ZeroVector, NumActiveFine);

		// Direct CSR assembly into the matrix's own storage: rows are independent, so two parallel passes --
		// (1) count each row's entries and sum its diagonal, then prefix-sum the row starts;
		// (2) fill each row's index/value slice in place (disjoint writes) and sort it by column (as Eigen requires)
		TArray<double> RowDiagSum;
		RowDiagSum.SetNumUninitialized(NumActiveFine);
		OutL0.resize(NumActiveFine, NumActiveFine);
		int32* OuterStarts = OutL0.outerIndexPtr();

		ParallelFor(NumActiveFine, [&Mesh, &Active, &EdgeCotWeights, &RowDiagSum, OuterStarts, bUseCotanWeights, LambdaScale, LambdaFalloffExponent](int32 CompactIdx)
		{
			const int32 VID = Active.VIDs[CompactIdx];
			double DLap = 0.0;
			int32 NumActiveNbrs = 0;
			Mesh.EnumerateVertexEdges(VID, [&Mesh, VID, &DLap, &NumActiveNbrs, &Active, bUseCotanWeights, &EdgeCotWeights](int32 EID)
			{
				const FDynamicMesh3::FEdge& Edge = Mesh.GetEdgeRef(EID);
				const int32 NbrVID = Edge.Vert.OtherElement(VID);
				DLap += bUseCotanWeights ? EdgeCotWeights[EID].load(std::memory_order_relaxed) : 1.0;
				NumActiveNbrs += (Active.VIDToCompact[NbrVID] != INDEX_NONE) ? 1 : 0;
			});
			// Anchor lambda = s * max(row-diagonal, 0) -> tessellation-independent pinning fraction s/(s+1)
			const double FalloffRamp = FMath::Max(0.0, 1.0 - (double)Active.Weights[CompactIdx]);
			const double AnchorScale = FMath::Max(0.0, (double)LambdaScale * FMath::Pow(FalloffRamp, LambdaFalloffExponent));
			const double RowLambda = AnchorScale * FMath::Max(DLap, 0.0);
			RowDiagSum[CompactIdx] = DLap + RowLambda;
			// Pinned (degenerate) rows hold a single identity entry; see the backstop in the fill pass
			OuterStarts[CompactIdx + 1] = (RowDiagSum[CompactIdx] > UE_DOUBLE_SMALL_NUMBER) ? (1 + NumActiveNbrs) : 1;
		});

		OuterStarts[0] = 0;
		for (int32 CompactIdx = 0; CompactIdx < NumActiveFine; ++CompactIdx)
		{
			OuterStarts[CompactIdx + 1] += OuterStarts[CompactIdx];
		}
		const int32 NumNonZero = OuterStarts[NumActiveFine];
		OutL0.resizeNonZeros(NumNonZero);
		int32* InnerIndices = OutL0.innerIndexPtr();
		double* Values = OutL0.valuePtr();
		const bool bLocked = Active.IsLocked();

		ParallelFor(NumActiveFine, [&Mesh, &Active, &EdgeCotWeights, &RowDiagSum, OuterStarts, InnerIndices, Values, &OutRhsTotal, bUseCotanWeights, bLocked](int32 CompactIdx)
		{
			const int32 VID = Active.VIDs[CompactIdx];
			const FVector3d OrigPos = Mesh.GetVertex(VID);
			const double DiagSum = RowDiagSum[CompactIdx];
			const int32 RowStart = OuterStarts[CompactIdx];
			if (DiagSum > UE_DOUBLE_SMALL_NUMBER)
			{
				// Diagonal first, then the ROI off-diagonals.
				int32 Cursor = RowStart;
				InnerIndices[Cursor] = CompactIdx;
				Values[Cursor] = DiagSum;
				++Cursor;
				// Displacement-form RHS: every neighbor (ROI + boundary) adds w_ij*(NbrPos - OrigPos) --
				// the weighted Laplacian of the original positions (projected onto the local ray direction for the ray-locked case)
				const FVector3d LockDir = bLocked ? Active.LockDirs[CompactIdx] : FVector3d::ZeroVector;
				FVector3d RhsAccum = FVector3d::ZeroVector;
				Mesh.EnumerateVertexEdges(VID, [&Mesh, VID, &OrigPos, &Cursor, &RhsAccum, &Active, InnerIndices, Values, bUseCotanWeights, bLocked, &LockDir, &EdgeCotWeights](int32 EID)
				{
					const FDynamicMesh3::FEdge& Edge = Mesh.GetEdgeRef(EID);
					const int32 NbrVID = Edge.Vert.OtherElement(VID);
					const double Weight = bUseCotanWeights ? EdgeCotWeights[EID].load(std::memory_order_relaxed) : 1.0;
					const FVector3d Diff = Mesh.GetVertex(NbrVID) - OrigPos;
					const int32 CompactNbr = Active.VIDToCompact[NbrVID];
					if (CompactNbr != INDEX_NONE)
					{
						InnerIndices[Cursor] = CompactNbr;
						// if ray-locked, we scale by the projection of neighbor ray direction onto our ray direction
						Values[Cursor] = bLocked ? (-Weight * LockDir.Dot(Active.LockDirs[CompactNbr])) : -Weight;
						++Cursor;
					}
					if (bLocked)
					{
						RhsAccum.X += Weight * Diff.Dot(LockDir);
					}
					else
					{
						RhsAccum += Weight * Diff;
					}
				});
				OutRhsTotal[CompactIdx] = RhsAccum;
				// Sort the row slice by column index (Eigen requires sorted inner indices), carrying the values along.
				Algo::SortBy(
					UE::Zip(TArrayView<int32>(InnerIndices + RowStart, Cursor - RowStart), TArrayView<double>(Values + RowStart, Cursor - RowStart)),
					[](const auto& Entry) { return Entry.template Get<0>(); });
			}
			else
			{
				// Backstop only: the per-triangle blend keeps DiagSum positive for any vert with incident triangles,
				// so this is reachable only for edgeless verts or non-finite positions (NaN fails the comparison above).
				// Pin the vertex at zero displacement
				InnerIndices[RowStart] = CompactIdx;
				Values[RowStart] = 1.0;
				OutRhsTotal[CompactIdx] = FVector3d::ZeroVector;
			}
		});
	}

	// Propagate the active fine set up the cluster hierarchy and build the per-level prolongation
	// matrices (coarse -> fine barycentric interpolation; P[L] maps level L+1 -> L). Level 0 is the fine ROI.
	void BuildProlongationMatrices(const UE::Geometry::MeshClusterSimplify::FClusterHierarchy& Hierarchy,
		const TArray<int32>& ActiveFineVIDs, TArray<FEigSparseMatrix>& OutPCompact)
	{
		using namespace UE::Geometry::MeshClusterSimplify;
		const int32 NumLevels = Hierarchy.Levels.Num();
		TArray<TArray<int32>> ActiveAtLevel;
		// Per-level cluster ID -> compact coarse row (direct-indexed, INDEX_NONE = not active).
		TArray<TArray<int32>> CompactIndexAtLevel;
		ActiveAtLevel.SetNum(NumLevels + 1);
		CompactIndexAtLevel.SetNum(NumLevels + 1);
		// CompactIndexAtLevel[0] stays empty: the propagation and P-chain builds only query coarse (level >= 1) indices.
		ActiveAtLevel[0] = ActiveFineVIDs;
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(BrushMultiGrid::PropagateActiveHierarchy);
			for (int32 LevelIdx = 0; LevelIdx < NumLevels; ++LevelIdx)
			{
				const FClusterToSourceMesh& ClusterMapping = Hierarchy.Levels[LevelIdx];
				// First-seen order assigns the compact coarse indices.
				TArray<int32>& CoarseCompact = CompactIndexAtLevel[LevelIdx + 1];
				CoarseCompact.Init(INDEX_NONE, ClusterMapping.ClusterToVID.Num());
				for (int32 SrcVID : ActiveAtLevel[LevelIdx])
				{
					if (!ClusterMapping.SourceVtxToClusters.IsValidIndex(SrcVID))
					{
						continue;
					}
					const FIndex3i& Clusters = ClusterMapping.SourceVtxToClusters[SrcVID];
					for (int32 Idx = 0; Idx < 3 && Clusters[Idx] != IndexConstants::InvalidID; ++Idx)
					{
						if (CoarseCompact[Clusters[Idx]] == INDEX_NONE)
						{
							CoarseCompact[Clusters[Idx]] = ActiveAtLevel[LevelIdx + 1].Num();
							ActiveAtLevel[LevelIdx + 1].Add(Clusters[Idx]);
						}
					}
				}
			}
		}

		OutPCompact.SetNum(NumLevels);
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(BrushMultiGrid::BuildPChain);
			for (int32 LevelIdx = 0; LevelIdx < NumLevels; ++LevelIdx)
			{
				const FClusterToSourceMesh& ClusterMapping = Hierarchy.Levels[LevelIdx];
				const TArray<int32>& ActiveFine = ActiveAtLevel[LevelIdx];
				const TArray<int32>& CoarseCompact = CompactIndexAtLevel[LevelIdx + 1];
				const int32 NumFine = ActiveFine.Num();
				const int32 NumCoarse = ActiveAtLevel[LevelIdx + 1].Num();

				// Direct CSR assembly (as in the L0 build): parallel count pass, prefix-sum, parallel fill.
				// Rows hold the <= 3 barycentric cluster refs of each fine vert.
				FEigSparseMatrix& P = OutPCompact[LevelIdx];
				P.resize(NumFine, NumCoarse);
				int32* Outer = P.outerIndexPtr();
				ParallelFor(NumFine, [&ClusterMapping, &ActiveFine, &CoarseCompact, Outer](int32 FineIdx)
				{
					const int32 SrcVID = ActiveFine[FineIdx];
					int32 Count = 0;
					if (ClusterMapping.SourceVtxToClusters.IsValidIndex(SrcVID))
					{
						const FIndex3i& Clusters = ClusterMapping.SourceVtxToClusters[SrcVID];
						for (int32 Idx = 0; Idx < 3; ++Idx)
						{
							Count += (Clusters[Idx] != IndexConstants::InvalidID && CoarseCompact[Clusters[Idx]] != INDEX_NONE) ? 1 : 0;
						}
					}
					Outer[FineIdx + 1] = Count;
				});
				Outer[0] = 0;
				for (int32 FineIdx = 0; FineIdx < NumFine; ++FineIdx)
				{
					Outer[FineIdx + 1] += Outer[FineIdx];
				}
				P.resizeNonZeros(Outer[NumFine]);
				int32* Inner = P.innerIndexPtr();
				double* Values = P.valuePtr();
				ParallelFor(NumFine, [&ClusterMapping, &ActiveFine, &CoarseCompact, Outer, Inner, Values](int32 FineIdx)
				{
					const int32 SrcVID = ActiveFine[FineIdx];
					if (!ClusterMapping.SourceVtxToClusters.IsValidIndex(SrcVID))
					{
						return;
					}
					const FIndex3i& Clusters = ClusterMapping.SourceVtxToClusters[SrcVID];
					const FVector3d& BaryWeights = ClusterMapping.SourceVtxToClusterWeights[SrcVID];
					const int32 RowStart = Outer[FineIdx];
					int32 Cursor = RowStart;
					for (int32 Idx = 0; Idx < 3; ++Idx)
					{
						if (Clusters[Idx] != IndexConstants::InvalidID && CoarseCompact[Clusters[Idx]] != INDEX_NONE)
						{
							Inner[Cursor] = CoarseCompact[Clusters[Idx]];
							Values[Cursor] = BaryWeights[Idx];
							++Cursor;
						}
					}
					// Sort the (<= 3) entries by column index (Eigen requires sorted inner indices), carrying the values along.
					Algo::SortBy(
						UE::Zip(TArrayView<int32>(Inner + RowStart, Cursor - RowStart), TArrayView<double>(Values + RowStart, Cursor - RowStart)),
						[](const auto& Entry) { return Entry.template Get<0>(); });
				});
			}
		}
	}

} // anonymous namespace

bool BuildBrushMultiGridData(const FDynamicMesh3& Mesh, FBrushMultiGridData& OutData)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BrushMultiGrid::BuildBrushMultiGridData);
	using namespace UE::Geometry::MeshClusterSimplify;

	OutData.Hierarchy.Levels.Reset();

	if (Mesh.VertexCount() == 0 || Mesh.EdgeCount() == 0)
	{
		return false;
	}

	double TotalLength = 0.0;
	int32 EdgeCount = 0;
	for (int32 EID : Mesh.EdgeIndicesItr())
	{
		const FDynamicMesh3::FEdge Edge = Mesh.GetEdge(EID);
		const FVector3d Vert0 = Mesh.GetVertex(Edge.Vert.A);
		const FVector3d Vert1 = Mesh.GetVertex(Edge.Vert.B);
		TotalLength += FVector3d::Distance(Vert0, Vert1);
		++EdgeCount;
	}
	const double AvgEdgeLength = (EdgeCount > 0) ? (TotalLength / EdgeCount) : 1.0;

	FHierarchyOptions HOpts;
	HOpts.LevelSimplifyOptions.PreserveEdges.Boundary = FSimplifyOptions::EConstraintLevel::Constrained;
	// Heuristically choose an aggressive initial coarsening (for speed, and b/c it seems to still converge well in practice)
	HOpts.LevelOneEdgeLength = AvgEdgeLength * 8.0;
	HOpts.EdgeLengthScalePerLevel = 2.0;
	HOpts.MaxLevels = 8;
	HOpts.MinClusterVertexCount = 10;

	if (!BuildClusterHierarchy(Mesh, OutData.Hierarchy, HOpts))
	{
		return false;
	}

	// Zero levels (a mesh too constrained to coarsen) is still usable: SolveSoftDirichlet falls back to a
	// single-level solve. Only an empty mesh or a hierarchy-build failure (handled above) is a real failure.
	return true;
}

// Soft-Dirichlet brush solve. See header doc for the math, parameters, and rationale.
void SolveSoftDirichlet(
	const FDynamicMesh3& Mesh,
	const UE::Geometry::MeshClusterSimplify::FClusterHierarchy& Hierarchy,
	const TArray<int32>& ActiveVerts,
	const TArray<float>& ActiveVertWeights,
	float LambdaScale,
	double LambdaFalloffExponent,
	TArray<FVector3d>& OutPositions,
	int32 NumVCycles,
	double Tol,
	bool bUseCotanWeights,
	TArrayView<const FVector3d> LockDirections,
	TArray<int32>* OutPerChannelIters,
	TArray<double>* OutPerChannelFinalRelResidual)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BrushMultiGrid::SolveSoftDirichlet);
	using namespace UE::Geometry::MeshClusterSimplify;

	// Solve only for moves along the lock directions when LockDirections is sized to the active verts.
	ensureMsgf(LockDirections.IsEmpty() || LockDirections.Num() == ActiveVerts.Num(),
		TEXT("LockDirections (%d) must be empty or match ActiveVerts (%d); doing a free 3D solve instead"),
		LockDirections.Num(), ActiveVerts.Num());
	const bool bLocked = (LockDirections.Num() == ActiveVerts.Num()) && (ActiveVerts.Num() > 0);

	// Compact the brush ROI to a dense [0, Num) index space, dropping zero-falloff verts. Verts just outside
	// the ROI become fixed Dirichlet values in the RHS, so the solved region's boundary is the ROI edge.
	FActiveFineVerts Active;
	Active.VIDs.Reserve(ActiveVerts.Num());
	Active.ToInputIdx.Reserve(ActiveVerts.Num());
	Active.Weights.Reserve(ActiveVerts.Num());
	Active.VIDToCompact.Init(INDEX_NONE, Mesh.MaxVertexID());
	if (bLocked)
	{
		Active.LockDirs.Reserve(ActiveVerts.Num());
	}
	for (int32 ActiveIdx = 0; ActiveIdx < ActiveVerts.Num(); ++ActiveIdx)
	{
		const int32 VID = ActiveVerts[ActiveIdx];
		if (Mesh.IsVertex(VID) && ActiveVertWeights[ActiveIdx] > 0.0f)
		{
			Active.VIDToCompact[VID] = Active.VIDs.Num();
			Active.VIDs.Add(VID);
			Active.ToInputIdx.Add(ActiveIdx);
			Active.Weights.Add(ActiveVertWeights[ActiveIdx]);
			if (bLocked)
			{
				FVector3d Dir = LockDirections[ActiveIdx];
				Dir.Normalize();
				Active.LockDirs.Add(Dir);
			}
		}
	}
	const int32 NumActiveFine = Active.Num();
	// Channels = number of dimensions to solve; 1 if locked to rays, 3 if solving for X Y Z
	const int32 NumChannels = bLocked ? 1 : 3;

	// Default output: every active vert stays at OrigPos. Active-fine subset gets overwritten.
	OutPositions.SetNumUninitialized(ActiveVerts.Num());
	for (int32 ActiveIdx = 0; ActiveIdx < ActiveVerts.Num(); ++ActiveIdx)
	{
		const int32 VID = ActiveVerts[ActiveIdx];
		OutPositions[ActiveIdx] = Mesh.IsVertex(VID) ? Mesh.GetVertex(VID) : FVector3d::ZeroVector;
	}
	if (NumActiveFine == 0)
	{
		return;
	}

	// Compute cotan edge weights w_ij = cotA + cotB for the Laplacian, accumulated over the ROI's triangles in parallel
	// Note: per-triangle rather than per-edge, to compute each triangle's cotans and quality once, and to avoid the costlier edge walk over the dynamic mesh
	// Note for degen triangles (that can make the solve indefinite, and get stuck or explode) we blend towards uniform weights.
	TArray<std::atomic<double>> EdgeCotWeights;
	if (bUseCotanWeights)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(BrushMultiGrid::BuildEdgeCotWeights);
		EdgeCotWeights.SetNumZeroed(Mesh.MaxEdgeID());
		ParallelFor(NumActiveFine, [&Mesh, &EdgeCotWeights, &Active](int32 CompactIdx)
		{
			const int32 OwnerVID = Active.VIDs[CompactIdx];
			Mesh.EnumerateVertexTriangles(OwnerVID, [&Mesh, &EdgeCotWeights, &Active, OwnerVID](int32 TID)
			{
				const FIndex3i Tri = Mesh.GetTriangle(TID);
				// Own this triangle only if OwnerVID is its smallest active corner, so each triangle is visited only once
				for (int32 SubIdx = 0; SubIdx < 3; ++SubIdx)
				{
					if (Tri[SubIdx] < OwnerVID && Active.VIDToCompact[Tri[SubIdx]] != INDEX_NONE)
					{
						return;
					}
				}
				const FVector3d PosA = Mesh.GetVertex(Tri.A);
				const FVector3d PosB = Mesh.GetVertex(Tri.B);
				const FVector3d PosC = Mesh.GetVertex(Tri.C);
				// Corner cots; each serves the opposite edge. VectorCot returns 0 for a degenerate triangle.
				double CotA = VectorUtil::VectorCot(PosB - PosA, PosC - PosA);
				double CotB = VectorUtil::VectorCot(PosA - PosB, PosC - PosB);
				double CotC = VectorUtil::VectorCot(PosA - PosC, PosB - PosC);
				// Mean-ratio quality in [0,1] (1 = equilateral, 0 = degenerate). A well-shaped triangle's cotan stencil is PSD,
				// but degenerate ones break that numerically, so the assembled operator can turn indefinite and the solve diverges. 
				// Below the threshold, we blend towards robustly-PSD uniform weights (.5 per half-edge) to remove the indefiniteness,
				// while above threshold, we keep cotan weights so well-shaped triangles don't drift tangentially.
				constexpr double DegenerateTriQualityThreshold = 0.1;
				constexpr double FourSqrt3 = 4.0 * FMathd::Sqrt3;
				const double L2Sum = (PosA - PosB).SquaredLength() + (PosB - PosC).SquaredLength() + (PosC - PosA).SquaredLength();
				const double Area = 0.5 * FVector3d::CrossProduct(PosB - PosA, PosC - PosA).Length();
				const double Quality = (L2Sum > UE_DOUBLE_SMALL_NUMBER) ? (FourSqrt3 * Area / L2Sum) : 0.0;
				const double Badness = FMath::Clamp(1.0 - Quality / DegenerateTriQualityThreshold, 0.0, 1.0);
				if (Badness > 0.0)
				{
					CotA = FMath::Lerp(CotA, 0.5, Badness);
					CotB = FMath::Lerp(CotB, 0.5, Badness);
					CotC = FMath::Lerp(CotC, 0.5, Badness);
				}
				// GetTriEdges order: [0]=(A,B), [1]=(B,C), [2]=(C,A); each edge takes its opposite corner's cot.
				// Note an edge gets at most two adds, and two-term FP addition is order-independent, so the accumulated weight is deterministic across thread schedules.
				const FIndex3i TriEdges = Mesh.GetTriEdges(TID);
				AtomicDoubleFetchAdd(EdgeCotWeights[TriEdges.A], CotC);
				AtomicDoubleFetchAdd(EdgeCotWeights[TriEdges.B], CotA);
				AtomicDoubleFetchAdd(EdgeCotWeights[TriEdges.C], CotB);
			});
		});
	}

	// Build the fine-level operator L0 and the per-channel displacement RHS (see BuildCompactL0).
	FEigSparseMatrix L0Compact;
	TArray<FVector3d> RhsTotal;
	BuildCompactL0(Mesh, Active, EdgeCotWeights,
		bUseCotanWeights, LambdaScale, LambdaFalloffExponent, L0Compact, RhsTotal);

	// Propagate the active set up the hierarchy and build the prolongation chain.
	TArray<FEigSparseMatrix> PCompact;
	BuildProlongationMatrices(Hierarchy, Active.VIDs, PCompact);

	constexpr int32 NumPreRelax = 2;
	constexpr int32 NumPostRelax = 2;
	constexpr int32 NumCoarseSolveIters = 30;

	TArray<FEigSparseMatrix> Ls;
	BuildMultiGridChain(L0Compact, PCompact, Ls);

	// Each channel solves L0*Delta = B for the move from OrigPos
	TArray<FEigVectorXd> PerChannelSolved;
	PerChannelSolved.SetNum(NumChannels);
	TArray<int32> PerChannelIters;
	PerChannelIters.SetNum(NumChannels);
	TArray<double> PerChannelRelResidual;
	PerChannelRelResidual.SetNum(NumChannels);

	ParallelFor(NumChannels, [&RhsTotal, &Ls, &PCompact, &PerChannelSolved, &PerChannelIters, &PerChannelRelResidual, NumActiveFine, Tol, NumVCycles, NumPreRelax, NumPostRelax, NumCoarseSolveIters, OutPerChannelFinalRelResidual](int32 Channel)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(BrushMultiGrid::SolveChannel);
		FEigVectorXd B(NumActiveFine);
		for (int32 CompactIdx = 0; CompactIdx < NumActiveFine; ++CompactIdx)
		{
			B[CompactIdx] = RhsTotal[CompactIdx][Channel];
		}

		// Displacement form: solve from a zero initial guess
		FEigVectorXd X = FEigVectorXd::Zero(NumActiveFine);

		// NumVCycles full V-cycles. Tol > 0 stops early on the full-resolution relative residual
		// Note computing the residual costs a fine-level mat*vec, so it's formed only if needed
		const bool bWantResidual = (Tol > 0.0) || (OutPerChannelFinalRelResidual != nullptr);
		const double InitialResNorm = bWantResidual ? B.norm() : 0.0;   // ||B - L0*0|| == ||B||
		const double SafeInitial = (InitialResNorm > UE_DOUBLE_SMALL_NUMBER) ? InitialResNorm : 1.0;

		double FinalRelRes = 0.0;
		int32 Iters = 0;
		for (int32 Cycle = 0; Cycle < NumVCycles; ++Cycle)
		{
			VCycle(0, Ls, PCompact, X, B, NumPreRelax, NumPostRelax, NumCoarseSolveIters);
			++Iters;
			if (Tol > 0.0)
			{
				FinalRelRes = (B - Ls[0] * X).norm() / SafeInitial;
				if (FinalRelRes < Tol)
				{
					break;
				}
			}
		}
		if (Tol <= 0.0 && OutPerChannelFinalRelResidual != nullptr)
		{
			FinalRelRes = (B - Ls[0] * X).norm() / SafeInitial;
		}

		PerChannelSolved[Channel] = MoveTemp(X);
		PerChannelIters[Channel] = Iters;
		PerChannelRelResidual[Channel] = FinalRelRes;
	});

	for (int32 CompactIdx = 0; CompactIdx < NumActiveFine; ++CompactIdx)
	{
		const FVector3d OrigPos = Mesh.GetVertex(Active.VIDs[CompactIdx]);
		// Recombine the channel displacements onto the original position
		const FVector3d NewPos = bLocked
			? (OrigPos + PerChannelSolved[0][CompactIdx] * Active.LockDirs[CompactIdx])
			: (OrigPos + FVector3d(PerChannelSolved[0][CompactIdx], PerChannelSolved[1][CompactIdx], PerChannelSolved[2][CompactIdx]));
		// On a non-finite solve, keep the OrigPos default written above rather than writing NaN/Inf.
		if (UE::Geometry::VectorUtil::IsFinite(NewPos))
		{
			OutPositions[Active.ToInputIdx[CompactIdx]] = NewPos;
		}
	}

	if (OutPerChannelIters)
	{
		*OutPerChannelIters = MoveTemp(PerChannelIters);
	}
	if (OutPerChannelFinalRelResidual)
	{
		*OutPerChannelFinalRelResidual = MoveTemp(PerChannelRelResidual);
	}
}

} // namespace UE::Geometry::BrushMultiGridSmoothing
