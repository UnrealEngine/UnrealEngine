// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Internal/JOULE/Solve/Relax/VSymBlock/VSymBlock.h"
#include "JOULECore/Internal/JOULE/Solve/Relax/VSymBlock/SymBlockSolver.h"
#include "JOULECore/Internal/JOULE/Solve/Relax/VSymBlock/VSymBlockCore.h"
#include "HAL/Platform.h"

#include <Eigen/SparseCholesky>

#include <algorithm>
#include <optional>
#include <vector>

class FCpuSymBlockSolver final : public JOULE::FSymBlockSolver
{
public:
	bool Factor(int32 N, int32 Nnz, const int32* Rp, const int32* Col, const double* HdVal) override
	{
		bOk = true;

		HVal.assign(HdVal, HdVal + Nnz);

		// If same pattern, ignore
		const bool bSamePattern = bAnalyzed && N == this->N && Nnz == this->Nnz
			&& std::equal(Rp, Rp + N + 1, PrevRp.begin())
			&& std::equal(Col, Col + Nnz, PrevCol.begin());

		if (!bSamePattern)
		{
			const Eigen::Map<const Eigen::SparseMatrix<double, Eigen::RowMajor, int32>> RowMajorView(N, N, Nnz, Rp, Col, HVal.data());
			A = RowMajorView;
			A.makeCompressed();
			
			// Do expensive analysis
			Llt.analyzePattern(A);

			const int32* Outer = A.outerIndexPtr();
			const int32* Inner = A.innerIndexPtr();
			
			ValSlot.assign(Nnz, -1);
			for (int32 Row = 0; Row < N; ++Row)
			{
				for (int32 Entry = Rp[Row]; Entry < Rp[Row + 1]; ++Entry)
				{
					const int32 Column = Col[Entry];
					int32 Lo = Outer[Column];
					int32 Hi = Outer[Column + 1];
					while (Lo < Hi)
					{
						const int32 Mid = (Lo + Hi) / 2;
						if (Inner[Mid] < Row)
						{
							Lo = Mid + 1;
						}
						else
						{
							Hi = Mid;
						}
					}

					// Inner[Lo] == Row (unique CSR entries -> exact slot).
					ValSlot[Entry] = Lo;
				}
			}

			PrevRp.assign(Rp, Rp + N + 1);
			PrevCol.assign(Col, Col + Nnz);
			this->N = N;
			this->Nnz = Nnz;
		}
		else
		{
			// Same just reuse it
			double* Values = A.valuePtr();
			for (int32 Entry = 0; Entry < Nnz; ++Entry)
			{
				Values[ValSlot[Entry]] = HVal[Entry];
			}
		}

		// Actual factorization, always computed
		Llt.factorize(A);
		bAnalyzed = true;

		if (Llt.info() != Eigen::Success)
		{
			bOk = false;
			return false;
		}

		return true;
	}

	bool Solve(const double* NegG, double* D) override
	{
		if (!bOk || !bAnalyzed)
		{
			return false;
		}

		const Eigen::PermutationMatrix<Eigen::Dynamic, Eigen::Dynamic, int32>& Perm = Llt.permutationP();
		const Eigen::PermutationMatrix<Eigen::Dynamic, Eigen::Dynamic, int32>& PermInv = Llt.permutationPinv();
		Scratch.resize(N);

		if (Perm.size() > 0)
		{
			for (int32 i = 0; i < N; ++i)
			{
				Scratch[Perm.indices()(i)] = NegG[i];
			}
		}
		else
		{
			std::copy(NegG, NegG + N, Scratch.begin());
		}

		Eigen::Map<Eigen::VectorXd> Work(Scratch.data(), N);
		Llt.matrixL().solveInPlace(Work);
		Llt.matrixU().solveInPlace(Work);

		if (PermInv.size() > 0)
		{
			for (int32 i = 0; i < N; ++i)
			{
				D[PermInv.indices()(i)] = Scratch[i];
			}
		}
		else
		{
			std::copy(Scratch.begin(), Scratch.end(), D);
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
	/** Size and nonzero count of the cached pattern */
	int32 N   = 0;
	int32 Nnz = 0;

	/** Host Hd values (from Factor's HdVal arg) */
	std::vector<double> HVal;

	/** Solve scratch: the permuted right-hand side, solved in place */
	std::vector<double> Scratch;

	/** N x N, UPPER stored (col >= row) */
	Eigen::SparseMatrix<double> A;

	/** The symbolic analyze + numeric factor of A */
	Eigen::SimplicialLLT<Eigen::SparseMatrix<double>, Eigen::Upper> Llt;

	/** A pattern has been analyzed at least once */
	bool bAnalyzed = false;

	/** The last factor / solve succeeded */
	bool bOk = true;

	/** Cached CSR pattern */
	std::vector<int32> PrevRp;
	std::vector<int32> PrevCol;

	/** CSR entry -> index into A.valuePtr() */
	std::vector<int32> ValSlot;
};

std::optional<JOULE::FMesh> JOULE::BijectiveSolveVSymBlock(const FBuildContext& Ctx, FMesh& Mesh,
                                             double WScaf, int32 MaxIter, double Reg, bool bVerbose, bool bProbe,
                                             FVizSink* Rec, const char* Track, int32 Step, int32 Cand,
                                             bool bStartAtTargetBlend)
{
	FCpuSymBlockSolver Solver;
	return BijectiveSolveVSymBlockCore(Ctx, Mesh, WScaf, MaxIter, Reg, bVerbose, bProbe, Solver, Rec, Track, Step,
	                                   Cand, bStartAtTargetBlend);
}
