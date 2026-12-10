// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Sampling/TextureSeamErasure.h"

#include "Containers/Map.h"
#include "Math/UnrealMathUtility.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Solvers/Internal/SparseMatrix.h"

#include <vector>

PRAGMA_DEFAULT_VISIBILITY_START
THIRD_PARTY_INCLUDES_START
#include <Eigen/SparseLU>
#include <Eigen/OrderingMethods>
THIRD_PARTY_INCLUDES_END
PRAGMA_DEFAULT_VISIBILITY_END

using namespace UE::Geometry;

namespace TextureSeamErasureLocals
{
	// Subclass of SparseLU to reduce the default reserve to 4 per input nnz, rather than the default of 20, to match our typical sparsity
	class FSparseLUSolver : public Eigen::SparseLU<FSparseMatrixD, Eigen::COLAMDOrdering<int>>
	{
	public:
		FSparseLUSolver()
		{
			m_perfv.fillfactor = 4;
		}
	};
}

struct UE::Geometry::Private::FTextureSeamErasureState
{
	FIntPoint Dimensions = FIntPoint::ZeroValue;
	TArray<int32> Texels;
	// One row per seam sample. Holds side A's bilinear weights minus side B's, scaled by the square root of the seam length per sample.
	FSparseMatrixD Rows;
	double SeamWeight = 1.0;
	double CostLimitScale = 1.0;

	TArray<double> TexelWeights;
	TextureSeamErasureLocals::FSparseLUSolver Solver;
	bool bFactorized = false;
};

namespace TextureSeamErasureLocals
{
	// Factorization work budget at a CostLimitScale of 1, in multiply-adds
	constexpr double DefaultFactorizationWorkBudget = 1e9;

	using FPermutation = Eigen::PermutationMatrix<Eigen::Dynamic, Eigen::Dynamic, int>;

	/**
	 * Helper to approximate cost of factorizing a matrix with SparseLU, so we can avoid hanging on very large solves.
	 * Counts the nonzeros of the Cholesky factor of a symmetric matrix under a symmetric permutation.
	 * @param InPermutation New index of each row and column.
	 * @return Sum of squared column counts of the factor, which approximates the factorization's multiply-adds.
	 *         If the nonzero count exceeds InBudget, stops early and returns a lower bound that also exceeds InBudget.
	 */
	double EstimateFactorizationWork(const FSparseMatrixD& InMatrix, const FPermutation& InPermutation, double InBudget)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(TextureSeamErasure::EstimateFactorizationWork);
		const int32 N = (int32)InMatrix.cols();

		const FPermutation OldIndex = InPermutation.inverse();

		// Count the factor's nonzeros row by row, without computing their values.
		// For row K of the factor, we walk up the elimination tree to K from each entry left of the diagonal in row K of InMatrix, and count the walked columns as nonzeros of the row.
		// Parent[Column] = row K to first reach Column via walk. Incrementally built during the count.
		TArray<int32> Parent;
		Parent.Init(INDEX_NONE, N);
		TArray<int32> Mark;
		Mark.Init(INDEX_NONE, N);
		// Counts start with the diagonal
		TArray<int64> ColumnCounts;
		ColumnCounts.Init(1, N);
		int64 Count = N;
		for (int32 K = 0; K < N; ++K)
		{
			Mark[K] = K;
			for (FSparseMatrixD::InnerIterator It(InMatrix, OldIndex.indices()(K)); It; ++It)
			{
				const int32 Row = InPermutation.indices()((int32)It.row());
				if (Row >= K)
				{
					continue;
				}
				int32 Column = Row;
				// Stop where this walk joins an earlier one for row K
				while (Mark[Column] != K)
				{
					if (Parent[Column] == INDEX_NONE)
					{
						Parent[Column] = K;
					}
					Mark[Column] = K;
					++ColumnCounts[Column];
					++Count;
					Column = Parent[Column];
				}
			}
			if (double(Count) > InBudget)
			{
				break;
			}
		}
		double Work = 0.0;
		for (int64 ColumnCount : ColumnCounts)
		{
			Work += double(ColumnCount) * double(ColumnCount);
		}
		return Work;
	}
}

FTextureSeamErasure::FTextureSeamErasure() = default;
FTextureSeamErasure::~FTextureSeamErasure() = default;
FTextureSeamErasure::FTextureSeamErasure(FTextureSeamErasure&&) = default;
FTextureSeamErasure& FTextureSeamErasure::operator=(FTextureSeamErasure&&) = default;

void FTextureSeamErasure::SetSeams(TConstArrayView<FTextureSeamEdgePair> InSeams, FIntPoint InDimensions, const FTextureSeamErasureOptions& InOptions)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FTextureSeamErasure::SetSeams);
	State = MakePimpl<Private::FTextureSeamErasureState>();
	State->Dimensions = InDimensions;
	State->SeamWeight = InOptions.SeamWeight;
	State->CostLimitScale = InOptions.CostLimitScale;
	if (InDimensions.X <= 0 || InDimensions.Y <= 0 || int64(InDimensions.X) * InDimensions.Y > MAX_int32)
	{
		return;
	}

	TMap<int32, int32> TexelToUnknown;
	std::vector<Eigen::Triplet<double>> Triplets;
	int32 NumRows = 0;
	const FVector2d Scale((double)InDimensions.X, (double)InDimensions.Y);

	auto AddBilinear = [&InDimensions, &Scale, &TexelToUnknown, this, &Triplets](int32 InRow, const FVector2d& InUV, double InRowScale)
	{
		const FVector2d Point = InUV * Scale - FVector2d(0.5, 0.5);
		const int32 X0 = FMath::FloorToInt32(Point.X);
		const int32 Y0 = FMath::FloorToInt32(Point.Y);
		const double FracX = Point.X - X0;
		const double FracY = Point.Y - Y0;
		const double Weights[4] = { (1.0 - FracX) * (1.0 - FracY), FracX * (1.0 - FracY), (1.0 - FracX) * FracY, FracX * FracY };
		for (int32 Corner = 0; Corner < 4; ++Corner)
		{
			if (Weights[Corner] == 0.0)
			{
				continue;
			}
			// Sample with clamp addressing
			const int32 X = FMath::Clamp(X0 + (Corner & 1), 0, InDimensions.X - 1);
			const int32 Y = FMath::Clamp(Y0 + (Corner >> 1), 0, InDimensions.Y - 1);
			const int32 Texel = Y * InDimensions.X + X;
			const int32* Found = TexelToUnknown.Find(Texel);
			const int32 Unknown = Found ? *Found : TexelToUnknown.Add(Texel, State->Texels.Add(Texel));
			Triplets.emplace_back(InRow, Unknown, InRowScale * Weights[Corner]);
		}
	};

	for (const FTextureSeamEdgePair& Seam : InSeams)
	{
		const double Length = FMath::Max(((Seam.A1 - Seam.A0) * Scale).Length(), ((Seam.B1 - Seam.B0) * Scale).Length());
		const int32 NumSamples = FMath::Max(2, FMath::CeilToInt32(Length * InOptions.SamplesPerTexel));
		// Each sample stands for Length / NumSamples texels of seam
		const double RowScale = FMath::Sqrt(Length / NumSamples);
		for (int32 Sample = 0; Sample < NumSamples; ++Sample)
		{
			const double T = (Sample + 0.5) / NumSamples;
			AddBilinear(NumRows, FMath::Lerp(Seam.A0, Seam.A1, T), RowScale);
			AddBilinear(NumRows, FMath::Lerp(Seam.B0, Seam.B1, T), -RowScale);
			++NumRows;
		}
	}

	State->Rows.resize(NumRows, State->Texels.Num());
	State->Rows.setFromTriplets(Triplets.begin(), Triplets.end());
}

TConstArrayView<int32> FTextureSeamErasure::GetTexels() const
{
	return State ? TConstArrayView<int32>(State->Texels) : TConstArrayView<int32>();
}

ETextureSeamErasureFactorizeResult FTextureSeamErasure::Factorize(TConstArrayView<double> InTexelWeights)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FTextureSeamErasure::Factorize);
	using namespace TextureSeamErasureLocals;
	if (!State)
	{
		return ETextureSeamErasureFactorizeResult::NoSeams;
	}
	State->bFactorized = false;
	if (State->Texels.IsEmpty())
	{
		return ETextureSeamErasureFactorizeResult::NoSeams;
	}
	if (InTexelWeights.Num() != State->Texels.Num())
	{
		return ETextureSeamErasureFactorizeResult::Failed;
	}
	State->TexelWeights = TArray<double>(InTexelWeights);

	const int32 N = State->Texels.Num();
	FSparseMatrixD WeightMatrix(N, N);
	WeightMatrix.reserve(Eigen::VectorXi::Constant(N, 1));
	for (int32 Unknown = 0; Unknown < N; ++Unknown)
	{
		WeightMatrix.insert(Unknown, Unknown) = InTexelWeights[Unknown];
	}
	FSparseMatrixD System = State->SeamWeight * FSparseMatrixD(State->Rows.transpose() * State->Rows) + WeightMatrix;
	System.makeCompressed();

	State->Solver.analyzePattern(System);

	// Bail if the matrix factorization looks too expensive
	if (State->CostLimitScale > 0.0)
	{
		const double WorkBudget = DefaultFactorizationWorkBudget * State->CostLimitScale;
		if (EstimateFactorizationWork(System, State->Solver.colsPermutation(), WorkBudget) > WorkBudget)
		{
			return ETextureSeamErasureFactorizeResult::OverCostBudget;
		}
	}

	// Diagonal pivots are stable for this symmetric positive definite system. They also keep the fill the estimate counted.
	State->Solver.setPivotThreshold(0.0);
	State->Solver.factorize(System);
	State->bFactorized = (State->Solver.info() == Eigen::Success);
	return State->bFactorized ? ETextureSeamErasureFactorizeResult::Success : ETextureSeamErasureFactorizeResult::Failed;
}

bool FTextureSeamErasure::IsFactorized() const
{
	return State && State->bFactorized;
}

bool FTextureSeamErasure::Solve(TConstArrayView<float> InBakedValues, TArrayView<float> OutValues) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FTextureSeamErasure::Solve);
	if (!IsFactorized() || InBakedValues.Num() != State->Texels.Num() || OutValues.Num() != State->Texels.Num())
	{
		return false;
	}
	const int32 N = State->Texels.Num();
	Eigen::VectorXd RightHandSide(N);
	for (int32 Unknown = 0; Unknown < N; ++Unknown)
	{
		RightHandSide[Unknown] = State->TexelWeights[Unknown] * (double)InBakedValues[Unknown];
	}
	const Eigen::VectorXd Solution = State->Solver.solve(RightHandSide);
	if (State->Solver.info() != Eigen::Success)
	{
		return false;
	}
	for (int32 Unknown = 0; Unknown < N; ++Unknown)
	{
		OutValues[Unknown] = (float)Solution[Unknown];
	}
	return true;
}
