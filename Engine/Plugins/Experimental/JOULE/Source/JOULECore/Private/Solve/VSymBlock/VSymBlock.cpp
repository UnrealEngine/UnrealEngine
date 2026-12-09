// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Solve/VSymBlock/VSymBlock.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/SymBlockSolver.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/VSymBlockCore.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULE/Core/JouleConfig.h"
#include "Async/ParallelFor.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/Platform.h"

#include <Eigen/SparseCholesky>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <optional>
#include <vector>

static constexpr double GHdDiagonalFloor = 1e-300;
static constexpr double GHdDampingFirst = 1e-10;
static constexpr double GHdDampingLast = 1e-2;
static constexpr double GHdDampingStep = 100.0;
static constexpr int32 GFactorWorkers = 8;
static constexpr int32 GFactorTasksPerWorker = 8;
static constexpr int32 GFactorMaxSplitPhases = 6;
static constexpr int32 GScatterGroup = 4;

class FPreorderedLlt final : public Eigen::SimplicialLLT<Eigen::SparseMatrix<double>, Eigen::Upper>
{
public:
	const int32* Parent() const
	{
		return m_parent.data();
	}

	int32* ColumnCounts()
	{
		return m_nonZerosPerCol.data();
	}

	Eigen::SparseMatrix<double>& Factor()
	{
		return m_matrix;
	}

	void SetFactorized(bool bSuccess)
	{
		m_info = bSuccess ? Eigen::Success : Eigen::NumericalIssue;
		m_factorizationIsOk = true;
	}
};

struct FFactorView
{
	/** Column starts of the permuted upper matrix */
	const int32* ApOuter = nullptr;

	/** Row of each permuted upper entry */
	const int32* ApInner = nullptr;

	/** Value of each permuted upper entry */
	const double* ApVal = nullptr;

	/** Elimination tree parent per column */
	const int32* Parent = nullptr;

	/** Entries written so far per column of L */
	int32* ColumnCounts = nullptr;

	/** Column starts of L */
	const int32* Lp = nullptr;

	/** Row of each entry of L */
	int32* Li = nullptr;

	/** Value of each entry of L */
	double* Lx = nullptr;

	/** Matrix dimension */
	int32 N = 0;
};

struct FFactorWorkspace
{
	/** Dense accumulator of the row being eliminated, all zero between rows */
	std::vector<double> Y;

	/** Per column: stamp of the last row whose reach visited it */
	std::vector<int64> Tags;

	/** Reach of the row being eliminated */
	std::vector<int32> Pattern;
};

struct FFactorTask
{
	/** First index into the scheduled row list */
	int32 Begin = 0;

	/** One past the last index into the scheduled row list */
	int32 End = 0;
};

struct FFactorPhase
{
	/** Row sets that can be eliminated concurrently */
	std::vector<FFactorTask> Tasks;
};

#if defined(_MSC_VER) && !defined(__clang__)
#pragma fp_contract(off)
#endif

static bool EliminateRow(const FFactorView& F, int32 Row, int64 Stamp, FFactorWorkspace& Workspace)
{
	double* Y = Workspace.Y.data();
	int64* Tags = Workspace.Tags.data();
	int32* Pattern = Workspace.Pattern.data();

	// Reach of the row through the elimination tree, in topological order
	Y[Row] = 0.0;
	int32 Top = F.N;
	Tags[Row] = Stamp;
	F.ColumnCounts[Row] = 0;
	for (int32 Entry = F.ApOuter[Row]; Entry < F.ApOuter[Row + 1]; ++Entry)
	{
		int32 Column = F.ApInner[Entry];
		if (Column <= Row)
		{
			Y[Column] += F.ApVal[Entry];
			int32 Len = 0;
			for (; Tags[Column] != Stamp; Column = F.Parent[Column])
			{
				Pattern[Len++] = Column;
				Tags[Column] = Stamp;
			}

			while (Len > 0)
			{
				Pattern[--Top] = Pattern[--Len];
			}
		}
	}

	// Sparse triangular solve for the row of L. The scatter mirrors the compiler's unrolling of Eigen's loop,
	// three unfused updates then a fused one per group of four and a fused remainder, so the bits match
	double Diagonal = Y[Row];
	Y[Row] = 0.0;
	for (; Top < F.N; ++Top)
	{
		const int32 Column = Pattern[Top];
		const double Yi = Y[Column] / F.Lx[F.Lp[Column]];
		Y[Column] = 0.0;
		const int32 End = F.Lp[Column] + F.ColumnCounts[Column];
		int32 Entry = F.Lp[Column] + 1;
		for (; Entry < End - (GScatterGroup - 1); Entry += GScatterGroup)
		{
			Y[F.Li[Entry]] -= F.Lx[Entry] * Yi;
			Y[F.Li[Entry + 1]] -= F.Lx[Entry + 1] * Yi;
			Y[F.Li[Entry + 2]] -= F.Lx[Entry + 2] * Yi;
			Y[F.Li[Entry + 3]] = std::fma(-F.Lx[Entry + 3], Yi, Y[F.Li[Entry + 3]]);
		}

		for (; Entry < End; ++Entry)
		{
			Y[F.Li[Entry]] = std::fma(-F.Lx[Entry], Yi, Y[F.Li[Entry]]);
		}

		Diagonal -= Yi * Yi;
		F.Li[End] = Row;
		F.Lx[End] = Yi;
		++F.ColumnCounts[Column];
	}

	const int32 Entry = F.Lp[Row] + F.ColumnCounts[Row]++;
	F.Li[Entry] = Row;
	if (Diagonal <= 0.0)
	{
		return false;
	}

	F.Lx[Entry] = std::sqrt(Diagonal);

	return true;
}

static void ForwardSolve(const Eigen::SparseMatrix<double>& L, double* X)
{
	const int32 N = static_cast<int32>(L.cols());
	const int32* Lp = L.outerIndexPtr();
	const int32* Li = L.innerIndexPtr();
	const double* Lx = L.valuePtr();
	for (int32 Column = 0; Column < N; ++Column)
	{
		const double Xi = X[Column];
		if (Xi != 0.0)
		{
			const int32 Begin = Lp[Column];
			const int32 End = Lp[Column + 1];
			const double Scaled = Xi / Lx[Begin];
			X[Column] = Scaled;
			for (int32 Entry = Begin + 1; Entry < End; ++Entry)
			{
				X[Li[Entry]] -= Scaled * Lx[Entry];
			}
		}
	}
}

static void BackwardSolve(const Eigen::SparseMatrix<double>& L, double* X)
{
	const int32 N = static_cast<int32>(L.cols());
	const int32* Lp = L.outerIndexPtr();
	const int32* Li = L.innerIndexPtr();
	const double* Lx = L.valuePtr();
	for (int32 Row = N - 1; Row >= 0; --Row)
	{
		const int32 Begin = Lp[Row];
		const int32 End = Lp[Row + 1];
		double Acc = X[Row];
		for (int32 Entry = Begin + 1; Entry < End; ++Entry)
		{
			Acc -= Lx[Entry] * X[Li[Entry]];
		}

		X[Row] = Acc / Lx[Begin];
	}
}

#if defined(_MSC_VER) && !defined(__clang__)
#pragma fp_contract(on)
#endif

static void CountRowWork(const FFactorView& F, std::vector<int64>& OutWork)
{
	std::vector<int32> ColumnCounts(F.N, 0);
	std::vector<int32> Tags(F.N, -1);
	std::vector<int32> Pattern(F.N);
	OutWork.assign(F.N, 0);
	for (int32 Row = 0; Row < F.N; ++Row)
	{
		Tags[Row] = Row;
		int32 Top = F.N;
		for (int32 Entry = F.ApOuter[Row]; Entry < F.ApOuter[Row + 1]; ++Entry)
		{
			int32 Column = F.ApInner[Entry];
			int32 Len = 0;
			for (; Tags[Column] != Row; Column = F.Parent[Column])
			{
				Pattern[Len++] = Column;
				Tags[Column] = Row;
			}

			while (Len > 0)
			{
				Pattern[--Top] = Pattern[--Len];
			}
		}

		int64 Work = 1;
		for (; Top < F.N; ++Top)
		{
			Work += ColumnCounts[Pattern[Top]] + 2;
			++ColumnCounts[Pattern[Top]];
		}

		OutWork[Row] = Work;
	}
}

static void BuildFactorSchedule(const int32* Parent, const std::vector<int64>& Work, int32 N, std::vector<FFactorPhase>& OutPhases, std::vector<int32>& OutRows)
{
	// Children lists and subtree work; a child always precedes its parent in the elimination order
	std::vector<int64> Subtree(Work);
	std::vector<int32> ChildStart(N + 1, 0);
	std::vector<int32> Children(N);
	std::vector<int32> Roots;
	int64 Remaining = 0;
	for (int32 Row = 0; Row < N; ++Row)
	{
		Remaining += Work[Row];
		if (Parent[Row] >= 0)
		{
			Subtree[Parent[Row]] += Subtree[Row];
			++ChildStart[Parent[Row] + 1];
		}
		else
		{
			Roots.push_back(Row);
		}
	}

	for (int32 Row = 0; Row < N; ++Row)
	{
		ChildStart[Row + 1] += ChildStart[Row];
	}

	std::vector<int32> Cursor(ChildStart.begin(), ChildStart.end() - 1);
	for (int32 Row = 0; Row < N; ++Row)
	{
		if (Parent[Row] >= 0)
		{
			Children[Cursor[Parent[Row]]++] = Row;
		}
	}

	// Each phase peels the subtrees heavier than its target and packs the rest into tasks; the peeled nodes
	// are ancestors of everything accepted and form the forest of the next phase
	std::vector<char> Done(N, 0);
	std::vector<int32> Candidates;
	std::vector<int32> Deferred;
	std::vector<int32> Stack;
	OutPhases.clear();
	OutRows.clear();
	OutRows.reserve(N);
	while (!Roots.empty())
	{
		const int64 Target = std::max<int64>(Remaining / (GFactorWorkers * GFactorTasksPerWorker), 1);
		const bool bSplit = static_cast<int32>(OutPhases.size()) < GFactorMaxSplitPhases;
		FFactorPhase Phase;
		FFactorTask Task;
		Task.Begin = static_cast<int32>(OutRows.size());
		int64 TaskWork = 0;
		Candidates = Roots;
		Deferred.clear();
		while (!Candidates.empty())
		{
			const int32 Node = Candidates.back();
			Candidates.pop_back();
			int32 NumLive = 0;
			for (int32 Child = ChildStart[Node]; Child < ChildStart[Node + 1]; ++Child)
			{
				NumLive += Done[Children[Child]] ? 0 : 1;
			}

			if (bSplit && Subtree[Node] > Target && NumLive > 0)
			{
				Deferred.push_back(Node);
				for (int32 Child = ChildStart[Node]; Child < ChildStart[Node + 1]; ++Child)
				{
					if (!Done[Children[Child]])
					{
						Candidates.push_back(Children[Child]);
					}
				}

				continue;
			}

			Stack.push_back(Node);
			while (!Stack.empty())
			{
				const int32 Row = Stack.back();
				Stack.pop_back();
				OutRows.push_back(Row);
				Done[Row] = 1;
				for (int32 Child = ChildStart[Row]; Child < ChildStart[Row + 1]; ++Child)
				{
					if (!Done[Children[Child]])
					{
						Stack.push_back(Children[Child]);
					}
				}
			}

			TaskWork += Subtree[Node];
			Remaining -= Subtree[Node];
			if (TaskWork >= Target)
			{
				Task.End = static_cast<int32>(OutRows.size());
				std::sort(OutRows.begin() + Task.Begin, OutRows.begin() + Task.End);
				Phase.Tasks.push_back(Task);
				Task.Begin = Task.End;
				TaskWork = 0;
			}
		}

		if (Task.Begin < static_cast<int32>(OutRows.size()))
		{
			Task.End = static_cast<int32>(OutRows.size());
			std::sort(OutRows.begin() + Task.Begin, OutRows.begin() + Task.End);
			Phase.Tasks.push_back(Task);
		}

		OutPhases.push_back(Phase);

		// Live subtree work of the deferred forest
		std::sort(Deferred.begin(), Deferred.end());
		for (int32 Node : Deferred)
		{
			Subtree[Node] = Work[Node];
		}

		Roots.clear();
		for (int32 Node : Deferred)
		{
			if (Parent[Node] >= 0)
			{
				Subtree[Parent[Node]] += Subtree[Node];
			}
			else
			{
				Roots.push_back(Node);
			}
		}
	}
}

class FCpuSymBlockSolver final : public JOULE::FSymBlockSolver
{
public:
	bool Factor(int32 N, int32 Nnz, const int32* Rp, const int32* Col, const double* HdVal) override
	{
		bOk = true;

		// If same pattern, ignore
		const bool bSamePattern = bAnalyzed && N == this->N && Nnz == this->Nnz
			&& std::equal(Rp, Rp + N + 1, PrevRp.begin())
			&& std::equal(Col, Col + Nnz, PrevCol.begin());

		if (!bSamePattern)
		{
			AnalyzePattern(N, Nnz, Rp, Col);
		}

		// Symmetric diagonal scaling: a near-degenerate triangle puts its 1/area^2 on a few rows, and a Cholesky
		// over entries spanning that range fails on cancellation although the matrix is definite; S H S with
		// S = diag(H)^-1/2 has a unit diagonal and factors, and the solve maps back through S
		Scale.assign(N, 1.0);
		for (int32 Row = 0; Row < N; ++Row)
		{
			if (DiagEntry[Row] >= 0)
			{
				Scale[Row] = 1.0 / std::sqrt(std::max(HdVal[DiagEntry[Row]], GHdDiagonalFloor));
			}
		}

		double* ApVal = Ap.valuePtr();
		for (int32 Row = 0; Row < N; ++Row)
		{
			for (int32 Entry = Rp[Row]; Entry < Rp[Row + 1]; ++Entry)
			{
				ApVal[ApSlot[Entry]] = HdVal[Entry] * (Scale[Row] * Scale[Col[Entry]]);
			}
		}

		// Actual factorization, always computed
		bAnalyzed = true;
		if (Factorize())
		{
			return true;
		}

		// A degenerate triangle's block dwarfs everything else on its rows by more than the precision, so its
		// null directions come out singular however the rest is scaled; damping every row by a fraction of its
		// own diagonal restores those directions relative to themselves and is negligible on the others
		for (double Damping = GHdDampingFirst; Damping <= GHdDampingLast; Damping *= GHdDampingStep)
		{
			for (int32 Row = 0; Row < N; ++Row)
			{
				const int32 Entry = DiagEntry[Row];
				if (Entry >= 0)
				{
					ApVal[ApSlot[Entry]] = (HdVal[Entry] * (Scale[Row] * Scale[Row])) * (1.0 + Damping);
				}
			}

			if (Factorize())
			{
				JOULE_LOG(Display, Solve, "[vsymblock] factor: damped the diagonal by %.0e after a cancellation failure", Damping);
				return true;
			}
		}

		ReportFactorFailure(N, Nnz, Rp, Col, HdVal);
		bOk = false;

		return false;
	}

	void ReportFactorFailure(int32 N, int32 Nnz, const int32* Rp, const int32* Col, const double* HdVal) const
	{
		int32 NonFinite = 0;
		int32 NonPositive = 0;
		int32 FirstBadRow = -1;
		double MinDiagonal = std::numeric_limits<double>::max();
		double MaxDiagonal = 0.0;
		double MaxOffDiagonal = 0.0;
		for (int32 Row = 0; Row < N; ++Row)
		{
			for (int32 Entry = Rp[Row]; Entry < Rp[Row + 1]; ++Entry)
			{
				const double Value = HdVal[Entry];
				if (!std::isfinite(Value))
				{
					++NonFinite;
					FirstBadRow = FirstBadRow < 0 ? Row : FirstBadRow;
				}
				else if (Col[Entry] == Row)
				{
					MinDiagonal = std::min(MinDiagonal, Value);
					MaxDiagonal = std::max(MaxDiagonal, Value);
					if (Value <= 0.0)
					{
						++NonPositive;
						FirstBadRow = FirstBadRow < 0 ? Row : FirstBadRow;
					}
				}
				else
				{
					MaxOffDiagonal = std::max(MaxOffDiagonal, std::abs(Value));
				}
			}
		}

		JOULE_LOG(Display, Solve, "[vsymblock] factor: %d dofs, %d entries, %d non-finite, %d non-positive diagonals, diagonal %.3g..%.3g, largest off-diagonal %.3g, first bad row %d (dof %d of vertex %d)",
			N, Nnz, NonFinite, NonPositive, MinDiagonal, MaxDiagonal, MaxOffDiagonal, FirstBadRow, FirstBadRow, FirstBadRow / 2);
	}

	bool Solve(const double* NegG, double* D) override
	{
		if (!bOk || !bAnalyzed)
		{
			return false;
		}

		const int32* Perm = Llt.permutationP().indices().data();
		const int32* PermInv = Llt.permutationPinv().indices().data();
		Scratch.resize(N);
		for (int32 i = 0; i < N; ++i)
		{
			Scratch[Perm[i]] = NegG[i] * Scale[i];
		}

		ForwardSolve(Llt.Factor(), Scratch.data());
		BackwardSolve(Llt.Factor(), Scratch.data());

		for (int32 i = 0; i < N; ++i)
		{
			const int32 Dof = PermInv[i];
			D[Dof] = Scratch[i] * Scale[Dof];
		}

		if (Llt.info() != Eigen::Success)
		{
			bOk = false;
			return false;
		}

		return true;
	}

	const char* Name() const override
	{
		return "vsymblock";
	}

private:
	void AnalyzePattern(int32 InN, int32 InNnz, const int32* Rp, const int32* Col)
	{
		// Column-major upper copy carrying each entry's CSR index as its value
		std::vector<double> EntryIndex(InNnz);
		for (int32 Entry = 0; Entry < InNnz; ++Entry)
		{
			EntryIndex[Entry] = static_cast<double>(Entry);
		}

		const Eigen::Map<const Eigen::SparseMatrix<double, Eigen::RowMajor, int32>> RowMajorView(InN, InN, InNnz, Rp, Col, EntryIndex.data());
		Eigen::SparseMatrix<double> A = RowMajorView;
		A.makeCompressed();

		// Do expensive analysis
		Llt.analyzePattern(A);

		// The permuted upper matrix the numeric factor reads; the carried indices give the value scatter map
		Ap.resize(InN, InN);
		Ap.selfadjointView<Eigen::Upper>() = A.selfadjointView<Eigen::Upper>().twistedBy(Llt.permutationP());
		ApSlot.assign(InNnz, -1);
		const double* ApIndex = Ap.valuePtr();
		const int32 ApNnz = static_cast<int32>(Ap.nonZeros());
		for (int32 Slot = 0; Slot < ApNnz; ++Slot)
		{
			ApSlot[static_cast<int32>(ApIndex[Slot])] = Slot;
		}

		DiagEntry.assign(InN, -1);
		for (int32 Row = 0; Row < InN; ++Row)
		{
			for (int32 Entry = Rp[Row]; Entry < Rp[Row + 1]; ++Entry)
			{
				if (Col[Entry] == Row)
				{
					DiagEntry[Row] = Entry;
				}
			}
		}

		PrevRp.assign(Rp, Rp + InN + 1);
		PrevCol.assign(Col, Col + InNnz);
		N = InN;
		Nnz = InNnz;

		std::vector<int64> Work;
		CountRowWork(MakeView(), Work);
		BuildFactorSchedule(Llt.Parent(), Work, InN, Phases, TaskRows);

		Workspaces.SetNum(GFactorWorkers);
		for (FFactorWorkspace& Workspace : Workspaces)
		{
			Workspace.Y.assign(InN, 0.0);
			Workspace.Tags.assign(InN, 0);
			Workspace.Pattern.assign(InN, 0);
		}
	}

	FFactorView MakeView()
	{
		FFactorView View;
		View.ApOuter = Ap.outerIndexPtr();
		View.ApInner = Ap.innerIndexPtr();
		View.ApVal = Ap.valuePtr();
		View.Parent = Llt.Parent();
		View.ColumnCounts = Llt.ColumnCounts();
		View.Lp = Llt.Factor().outerIndexPtr();
		View.Li = Llt.Factor().innerIndexPtr();
		View.Lx = Llt.Factor().valuePtr();
		View.N = N;

		return View;
	}

	bool Factorize()
	{
		++Epoch;
		const FFactorView View = MakeView();
		const int64 EpochStamp = Epoch * static_cast<int64>(N);
		std::atomic<bool> bFailed(false);
		for (const FFactorPhase& Phase : Phases)
		{
			ParallelForWithExistingTaskContext(TEXT("VSymBlock.Factor"),
			                                   MakeArrayView(Workspaces),
			                                   static_cast<int32>(Phase.Tasks.size()),
			                                   1,
			                                   [&](FFactorWorkspace& Workspace, int32 TaskIndex)
			{
				const FFactorTask& Task = Phase.Tasks[TaskIndex];
				for (int32 Index = Task.Begin; Index < Task.End && !bFailed.load(std::memory_order_relaxed); ++Index)
				{
					const int32 Row = TaskRows[Index];
					if (!EliminateRow(View, Row, EpochStamp + Row, Workspace))
					{
						bFailed.store(true, std::memory_order_relaxed);
					}
				}
			});

			if (bFailed)
			{
				break;
			}
		}

		Llt.SetFactorized(!bFailed);

		return !bFailed;
	}

	/** Size and nonzero count of the cached pattern */
	int32 N   = 0;
	int32 Nnz = 0;

	/** Per dof: diag(Hd)^-1/2, the symmetric scaling the factor was taken under */
	std::vector<double> Scale;

	/** Solve scratch: the permuted right-hand side, solved in place */
	std::vector<double> Scratch;

	/** Permuted upper matrix the factor is taken from */
	Eigen::SparseMatrix<double> Ap;

	/** The symbolic analyze of Ap and the numeric factor L */
	FPreorderedLlt Llt;

	/** A pattern has been analyzed at least once */
	bool bAnalyzed = false;

	/** The last factor / solve succeeded */
	bool bOk = true;

	/** Cached CSR pattern */
	std::vector<int32> PrevRp;
	std::vector<int32> PrevCol;

	/** CSR entry -> index into Ap.valuePtr() */
	std::vector<int32> ApSlot;

	/** Per dof: CSR entry of its diagonal */
	std::vector<int32> DiagEntry;

	/** Elimination phases of independent subtree tasks */
	std::vector<FFactorPhase> Phases;

	/** Rows of every task, ascending within a task */
	std::vector<int32> TaskRows;

	/** One per concurrent elimination task */
	TArray<FFactorWorkspace> Workspaces;

	/** Numeric factorizations so far, stamps the reach tags */
	int64 Epoch = 0;
};

std::optional<JOULE::FMesh> JOULE::BijectiveSolveVSymBlock(const FBuildContext& Ctx, FChart& Chart,
                                             double WScaf, int32 MaxIter, double Reg, bool bVerbose, bool bProbe,
                                             FVizSink* Rec, const char* Track, int32 Step, int32 Cand,
                                             bool bStartAtTargetBlend)
{
	FCpuSymBlockSolver Solver;
	return BijectiveSolveVSymBlockCore(Ctx, Chart, WScaf, MaxIter, Reg, bVerbose, bProbe, Solver, Rec, Track, Step,
	                                   Cand, bStartAtTargetBlend);
}
