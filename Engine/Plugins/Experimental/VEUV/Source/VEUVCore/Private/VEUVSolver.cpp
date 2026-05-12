// Copyright Epic Games, Inc. All Rights Reserved.

#include "VEUVSolver.h"
#include "VEUVCharting.h"
#include "VEUVGeometry.h"
#include "VEUVSampling.h"
#include "VEUVSchedulers.h"
#include "Async/ParallelFor.h"

struct FResidualMatrix
{
	Eigen::MatrixXf Hessian;
	Eigen::VectorXf G;
};

static VEUV::FSparseResidualRowControl& AllocateControl(VEUV::FSparseResidualArray& Array, int32 InfluenceCount, int32 RowCount)
{
	check(InfluenceCount < 255 && RowCount < 255);

	// Validate bounds
	check(Array.ControlOffset < Array.Controls.Num());
	check(Array.IndexOffset + InfluenceCount <= Array.Indices.Num());
	check(Array.RowOffset + RowCount <= Array.Rows.Num());
	check(Array.JacobianOffset + InfluenceCount * RowCount * 2 <= Array.JacobianResiduals.Num());

	// Allocate control
	VEUV::FSparseResidualRowControl& Control = Array.Controls[Array.ControlOffset++];
	Control.InfluenceCount = static_cast<uint8>(InfluenceCount);
	Control.RowCount       = static_cast<uint8>(RowCount);

	// Allocate index span
	Control.InfluenceOffset = Array.IndexOffset;
	Array.IndexOffset += InfluenceCount;

	// Allocate row span
	Control.RowOffset = Array.RowOffset;
	Array.RowOffset += RowCount;

	// Allocate jacobian span
	int32 JacobianOffset = Array.JacobianOffset;
	Array.JacobianOffset += InfluenceCount * RowCount * 2;

	// Set jacobian offsets for each row
	for (int32 i = 0; i < RowCount; i++)
	{
		VEUV::FSparseResidualRow& Row = Array.Rows[Control.RowOffset + i];
		Row.JacobianResidualOffset = JacobianOffset + i * InfluenceCount * 2;
	}

	return Control;
}

static void SortControl(VEUV::FSparseResidualArray& Array, VEUV::FSparseResidualRowControl& Control)
{
	// TODO: Rework the sorting, in most cases we can avoid it by just emitting it in the right order
	for (int32 i = 1; i < Control.InfluenceCount; i++)
	{
		for (int32 j = i; j > 0; j--)
		{
			if (Array.Indices[Control.InfluenceOffset + j - 1] <= Array.Indices[Control.InfluenceOffset + j])
			{
				break;
			}

			Swap(Array.Indices[Control.InfluenceOffset + j - 1], Array.Indices[Control.InfluenceOffset + j]);

			for (int32 RowIndex = 0; RowIndex < Control.RowCount; RowIndex++)
			{
				VEUV::FSparseResidualRow& Row = Array.Rows[Control.RowOffset + RowIndex];

				Swap(Array.JacobianResiduals[Row.JacobianResidualOffset + (j - 1) * 2 + 0],
					 Array.JacobianResiduals[Row.JacobianResidualOffset + j * 2 + 0]);
				Swap(Array.JacobianResiduals[Row.JacobianResidualOffset + (j - 1) * 2 + 1],
					 Array.JacobianResiduals[Row.JacobianResidualOffset + j * 2 + 1]);
			}
		}
	}
}

static void SortArray(VEUV::FSparseResidualArray& Array)
{
	ParallelFor(Array.ControlOffset, [&](int32 i)
	{
		SortControl(Array, Array.Controls[i]);
	});
}

FResidualMatrix CreateResidualMatrix(uint32 UnknownCount)
{
	FResidualMatrix Set;
	Set.Hessian = Eigen::MatrixXf::Zero(UnknownCount * 2, UnknownCount * 2);
	Set.G = Eigen::VectorXf::Zero(UnknownCount * 2);
	return MoveTemp(Set);
}

void MultiplyLocalResidualsWithGlobalScatter(const VEUV::FSparseResidualArray& Array, uint32 ControlOffset, FResidualMatrix& Set)
{
	const int32* RESTRICT IndexData    = Array.Indices.GetData();
	const float* RESTRICT JacobianData = Array.JacobianResiduals.GetData();
	
	float* RESTRICT HessianData = Set.Hessian.data();
	float* RESTRICT GData       = Set.G.data();
	
	const int32 HessianStride = static_cast<int32>(Set.Hessian.outerStride());

	// With the control grouping, we can do local multiplications with global scatters since they always end up in coherent blocks
	for (int32 i = ControlOffset; i < Array.ControlOffset; i++)
	{
		const VEUV::FSparseResidualRowControl& Control = Array.Controls[i];
		const int32 InfluenceCountUV = Control.InfluenceCount * 2;
		
		// May be skipped for parallelism
		if (!InfluenceCountUV)
		{
			continue;
		}

		// Get the global indices
		int32 GlobalIndices[16];
		for (int32 C = 0; C < InfluenceCountUV; C++)
		{
			GlobalIndices[C] = IndexData[Control.InfluenceOffset + C / 2] * 2 + C % 2;
		}

		// Multiply into local states
		// TODO: Maybe Eigen handles the lmul better?
		float LocalHessian[16 * 16] = {};
		float LocalGTarget[16]      = {};

		for (int32 RowIndex = 0; RowIndex < Control.RowCount; RowIndex++)
		{
			const VEUV::FSparseResidualRow& Row = Array.Rows[Control.RowOffset + RowIndex];
			const float* RESTRICT RowJacobian = JacobianData + Row.JacobianResidualOffset;

			// Accumulate targets
			for (int32 InfIndex = 0; InfIndex < InfluenceCountUV; InfIndex++)
			{
				LocalGTarget[InfIndex] += Row.Target * RowJacobian[InfIndex];
			}

			// Accumulate hessian
			for (int32 A = 0; A < InfluenceCountUV; A++)
			{
				const float ValueA = RowJacobian[A];
				for (int32 B = A; B < InfluenceCountUV; B++)
				{
					float ValueB = RowJacobian[B];
					LocalHessian[A * 16 + B] += ValueA * ValueB;
				}
			}
		}

		// Scatter gradient
		for (int32 InfIndex = 0; InfIndex < InfluenceCountUV; InfIndex++)
		{
			GData[GlobalIndices[InfIndex]] += LocalGTarget[InfIndex];
		}

		// Scatter upper triangle, bottom is mirrored through self-adjoint view later
		for (int32 A = 0; A < InfluenceCountUV; A++)
		{
			const int32 IdxA = GlobalIndices[A];
			for (int32 B = A; B < InfluenceCountUV; B++)
			{
				const int32 IdxB = GlobalIndices[B];
				HessianData[IdxB * HessianStride + IdxA] += LocalHessian[A * 16 + B];
			}
		}
	}
}

static void RegularizeInPlace(
	const VEUV::FVoxelGrid& Grid,
	const VEUV::FSolveRegion& Region,
	const VEUV::FLocalSolveContext& LocalSolve,
	FResidualMatrix& Set,
	int32 UnknownCount)
{
	// Mirror the hessian, global scatter only applies it to the upper half
	Set.Hessian = Set.Hessian.selfadjointView<Eigen::Upper>();

	// Discrete Laplacian regularization
	if (Grid.Config.Solver.bEnableDiscreteLaplace)
	{
		float Alpha = 1e-3f;
		Eigen::Vector3f Extent = Grid.Voxels[0].LogicalMax - Grid.Voxels[0].LogicalMin;
		
		// TODO: This isn't correct, it can be non-uniform
		float FieldNudge = Alpha * std::sqrt(Extent.x());

		// TODO: This is a little bit ugly, written in haste
		for (int32 VoxelIdx : Region.VoxelIndices)
		{
			const VEUV::FVoxelData& Voxel = Grid.Voxels[VoxelIdx];
			
			// No samples imply no allocated corners, in which case there's nothing to do
			if (Voxel.Samples.IsEmpty())
			{
				continue;
			}

			// Apply the discrete operator uniformly, just positive edges *should* be enough
			for (const VEUV::FVoxelEdge& Edge : VEUV::GVoxelLocalPositiveEdges)
			{
				int32 A = Grid.GetCornerIndex(Voxel.ID.x() + Edge.A.x(), Voxel.ID.y() + Edge.A.y(), Voxel.ID.z() + Edge.A.z());
				int32 B = Grid.GetCornerIndex(Voxel.ID.x() + Edge.B.x(), Voxel.ID.y() + Edge.B.y(), Voxel.ID.z() + Edge.B.z());

				// Get A corner
				if (!LocalSolve.CornerStates.IsEmpty())
				{
					if (const VEUV::FLocalCornerState* State = LocalSolve.CornerStates.Find(A))
					{
						A = State->bSolved ? INDEX_NONE : State->Mapping;
					}
					else
					{
						continue;
					}
				}

				// Get B corner
				if (!LocalSolve.CornerStates.IsEmpty())
				{
					if (const VEUV::FLocalCornerState* State = LocalSolve.CornerStates.Find(B))
					{
						B = State->bSolved ? INDEX_NONE : State->Mapping;
					}
					else
					{
						continue;
					}
				}

				// Must be either or
				check(A == INDEX_NONE || A < UnknownCount);
				check(B == INDEX_NONE || B < UnknownCount);

				// Apply nudge to all allocated U corners
				if (A != INDEX_NONE) { Set.Hessian(A * 2 + 0, A * 2 + 0) += FieldNudge; }
				if (B != INDEX_NONE) { Set.Hessian(B * 2 + 0, B * 2 + 0) += FieldNudge; }
				if (A != INDEX_NONE && B != INDEX_NONE) { Set.Hessian(A * 2 + 0, B * 2 + 0) -= FieldNudge; }
				if (A != INDEX_NONE && B != INDEX_NONE) { Set.Hessian(B * 2 + 0, A * 2 + 0) -= FieldNudge; }

				// Apply nudge to all allocated V corners
				if (A != INDEX_NONE) { Set.Hessian(A * 2 + 1, A * 2 + 1) += FieldNudge; }
				if (B != INDEX_NONE) { Set.Hessian(B * 2 + 1, B * 2 + 1) += FieldNudge; }
				if (A != INDEX_NONE && B != INDEX_NONE) { Set.Hessian(A * 2 + 1, B * 2 + 1) -= FieldNudge; }
				if (A != INDEX_NONE && B != INDEX_NONE) { Set.Hessian(B * 2 + 1, A * 2 + 1) -= FieldNudge; }
			}
		}
	}

	// Apply a gentle damping coefficient
	if (Grid.Config.Solver.bEnableDiagonalLMDamping)
	{
		float DiagNudge = Grid.Config.Solver.DiagonalNudgeAlpha * Set.Hessian.diagonal().mean();
		Set.Hessian.diagonal().array() += DiagNudge;
	}
}

static Eigen::VectorXf SolveFromResidualsInPlace(
	const VEUV::FVoxelGrid& Grid,
	const VEUV::FSolveRegion& Region,
	const VEUV::FLocalSolveContext& LocalSolve,
	FResidualMatrix& Set,
	int32 UnknownCount)
{
	RegularizeInPlace(Grid, Region, LocalSolve, Set, UnknownCount);
	
	// Standard Cholesky
	Eigen::LLT<Eigen::MatrixXf> Cholesky;
	Cholesky.compute(Set.Hessian);
	return Cholesky.solve(Set.G);
}

static float ComputeSampleResidual78(
	const VEUV::FVoxelGrid& Grid,
	const VEUV::FSolveRegion& Region,
	VEUV::FLocalSolveContext& LocalSolve,
	const VEUV::FVoxelData& Voxel,
	bool bCaptureError)
{
	Eigen::Vector3f VoxelExtent = Voxel.LogicalMax - Voxel.LogicalMin;

	TArray<int32> ControlIndices;
	ControlIndices.SetNumUninitialized(Voxel.Samples.Num());
	
	// Preallocate control structures
	for (int32 i = 0; i < Voxel.Samples.Num(); i++)
	{
		ControlIndices[i] = LocalSolve.SparseResiduals.ControlOffset;
		AllocateControl(LocalSolve.SparseResiduals, 8, 6);
	}
	
	// Computed per sample
	ParallelFor(Voxel.Samples.Num(), [&](int32 SampleIndex)
	{
		const VEUV::FSampleData& Sample = Voxel.Samples[SampleIndex];
		
		Eigen::Vector3f NormPos = (Sample.Position - Voxel.LogicalMin).cwiseQuotient(VoxelExtent);

		struct FUnknown
		{
			Eigen::Vector3f J_c;
			Eigen::Vector3f NxJc;
			Eigen::Vector3f JxNc;
			int32 Idx;
		};

		FUnknown Unknowns[8];
		int32 UnknownCount = 0;

		float R7xB = 0, R7yB = 0, R7zB = 0;
		float R8xB = 0, R8yB = 0, R8zB = 0;

		Eigen::Vector3f UVPD[8];
		VEUV::Geometry::GetTrilinearPartialXYZDerivatives(NormPos.x(), NormPos.y(), NormPos.z(), UVPD);

		// Evaluate against all corners
		for (int32 i = 0; i < 2; i++)
		{
			for (int32 j = 0; j < 2; j++)
			{
				for (int32 k = 0; k < 2; k++)
				{
					int32 CornerIdx = Grid.GetCornerIndex(Voxel.ID.x() + i, Voxel.ID.y() + j, Voxel.ID.z() + k);

					// Get corner lattice
					VEUV::FLocalCornerState Lattice;
					if (!LocalSolve.CornerStates.IsEmpty())
					{
						// May not be mapped
						const VEUV::FLocalCornerState* Found = LocalSolve.CornerStates.Find(CornerIdx);
						if (!Found)
						{
							continue;
						}
						
						Lattice = *Found;
						CornerIdx = Lattice.Mapping;
					}

					Eigen::Vector3f J_c  = UVPD[i * 4 + j * 2 + k].cwiseQuotient(VoxelExtent);
					Eigen::Vector3f NxJc = Sample.Normal.cross(J_c);
					Eigen::Vector3f JxNc = J_c.cross(Sample.Normal);

					// If the lattice is solved, we instead apply it on the target
					if (!Lattice.bSolved)
					{
						FUnknown& Unknown = Unknowns[UnknownCount++];
						Unknown.J_c = J_c;
						Unknown.NxJc = NxJc;
						Unknown.JxNc = JxNc;
						Unknown.Idx = CornerIdx;
					}
					else
					{
						float SolvedU = Region.SolvedUV(CornerIdx * 2 + 0);
						float SolvedV = Region.SolvedUV(CornerIdx * 2 + 1);

						R7xB -= NxJc.x() * SolvedU + (-J_c.x()) * SolvedV;
						R7yB -= NxJc.y() * SolvedU + (-J_c.y()) * SolvedV;
						R7zB -= NxJc.z() * SolvedU + (-J_c.z()) * SolvedV;

						R8xB -= (-J_c.x()) * SolvedU + JxNc.x() * SolvedV;
						R8yB -= (-J_c.y()) * SolvedU + JxNc.y() * SolvedV;
						R8zB -= (-J_c.z()) * SolvedU + JxNc.z() * SolvedV;
					}
				}
			}
		}
			
		// Overwrite the actual influence count
		VEUV::FSparseResidualRowControl& Control = LocalSolve.SparseResiduals.Controls[ControlIndices[SampleIndex]];
		Control.InfluenceCount = UnknownCount;

		// All solved?
		if (UnknownCount == 0)
		{
			return;
		}

		// Get rows
		VEUV::FSparseResidualRow& R7x = LocalSolve.SparseResiduals.Rows[Control.RowOffset + 0];
		VEUV::FSparseResidualRow& R7y = LocalSolve.SparseResiduals.Rows[Control.RowOffset + 1];
		VEUV::FSparseResidualRow& R7z = LocalSolve.SparseResiduals.Rows[Control.RowOffset + 2];
		VEUV::FSparseResidualRow& R8x = LocalSolve.SparseResiduals.Rows[Control.RowOffset + 3];
		VEUV::FSparseResidualRow& R8y = LocalSolve.SparseResiduals.Rows[Control.RowOffset + 4];
		VEUV::FSparseResidualRow& R8z = LocalSolve.SparseResiduals.Rows[Control.RowOffset + 5];

		// Assign targets
		R7x.Target = R7xB; 
		R7y.Target = R7yB;
		R7z.Target = R7zB;
		R8x.Target = R8xB; 
		R8y.Target = R8yB;
		R8z.Target = R8zB;

		// Accumulate all unknowns
		for (int32 Idx = 0; Idx < UnknownCount; Idx++)
		{
			const FUnknown& Unknown = Unknowns[Idx];
			LocalSolve.SparseResiduals.Indices[Control.InfluenceOffset + Idx] = Unknown.Idx;

			LocalSolve.SparseResiduals.JacobianResiduals[R7x.JacobianResidualOffset + Idx * 2 + 0] = Unknown.NxJc.x();
			LocalSolve.SparseResiduals.JacobianResiduals[R7x.JacobianResidualOffset + Idx * 2 + 1] = -Unknown.J_c.x();
			LocalSolve.SparseResiduals.JacobianResiduals[R7y.JacobianResidualOffset + Idx * 2 + 0] = Unknown.NxJc.y();
			LocalSolve.SparseResiduals.JacobianResiduals[R7y.JacobianResidualOffset + Idx * 2 + 1] = -Unknown.J_c.y();
			LocalSolve.SparseResiduals.JacobianResiduals[R7z.JacobianResidualOffset + Idx * 2 + 0] = Unknown.NxJc.z();
			LocalSolve.SparseResiduals.JacobianResiduals[R7z.JacobianResidualOffset + Idx * 2 + 1] = -Unknown.J_c.z();

			LocalSolve.SparseResiduals.JacobianResiduals[R8x.JacobianResidualOffset + Idx * 2 + 0] = -Unknown.J_c.x();
			LocalSolve.SparseResiduals.JacobianResiduals[R8x.JacobianResidualOffset + Idx * 2 + 1] = Unknown.JxNc.x();
			LocalSolve.SparseResiduals.JacobianResiduals[R8y.JacobianResidualOffset + Idx * 2 + 0] = -Unknown.J_c.y();
			LocalSolve.SparseResiduals.JacobianResiduals[R8y.JacobianResidualOffset + Idx * 2 + 1] = Unknown.JxNc.y();
			LocalSolve.SparseResiduals.JacobianResiduals[R8z.JacobianResidualOffset + Idx * 2 + 0] = -Unknown.J_c.z();
			LocalSolve.SparseResiduals.JacobianResiduals[R8z.JacobianResidualOffset + Idx * 2 + 1] = Unknown.JxNc.z();
		}
	});

	// Sort the control structure for sparse multiplications
	SortArray(LocalSolve.SparseResiduals);
	
	if (bCaptureError)
	{
		TArray<float> Errors;
		Errors.SetNumUninitialized(Voxel.Samples.Num());
		
		// Evaluate error on all samples
		ParallelFor(Voxel.Samples.Num(), [&](int32 i)
		{
			Errors[i] = VEUV::FSampling::EvaluateSampleErrorR78(Grid, Region, Voxel, Voxel.Samples[i]);
		});
		
		float ErrorSum = 0.0f;
		for (float Error : Errors)
		{
			ErrorSum += Error;
		}
		
		return ErrorSum;
	}
	
	return 0;
}
	
struct FImplicitGradients
{
	FImplicitGradients& operator+=(const FImplicitGradients& Other)
	{
		G_R78 += Other.G_R78;
		T_R78 += Other.T_R78;
		
		if (Other.G_R9ab.size())
		{
			G_R9ab += Other.G_R9ab;
			T_R9ab += Other.T_R9ab;
		}
		
		SurfaceError += Other.SurfaceError;
		return *this;
	}
	
	Eigen::VectorXf G_R78;
	Eigen::VectorXf G_R9ab;
	float T_R78 = 0;
	float T_R9ab = 0;
	float SurfaceError = 0;
};

static FImplicitGradients ImplicitGradientResidualR78_9ab(
	const VEUV::FVoxelGrid& Grid,
	const VEUV::FSolveRegion& Region,
	const VEUV::FVoxelData& Voxel,
	bool bCaptureError)
{
	Eigen::Vector3f VoxelExtent = Voxel.LogicalMax - Voxel.LogicalMin;

	// Worker task contexts
	TArray<FImplicitGradients> Tasks;

	// Computed per sample
	ParallelForWithTaskContext(Tasks, Voxel.Samples.Num(), [&](FImplicitGradients& Data, int32 SampleIndex)
	{
		const VEUV::FSampleData& Sample = Voxel.Samples[SampleIndex];

		// Normalize sample
		Eigen::Vector3f NormPos = (Sample.Position - Voxel.LogicalMin).cwiseQuotient(VoxelExtent);
			
		// Setup sample data
		if (!Data.G_R78.size())
		{
			Data.G_R78 = Eigen::VectorXf::Zero(Region.SolvedUV.size());
			Data.G_R9ab = Eigen::VectorXf::Zero(Region.SolvedUV.size());
		}
		
		Eigen::Vector3f UVPD[8];
		VEUV::Geometry::GetTrilinearPartialXYZDerivatives(NormPos.x(), NormPos.y(), NormPos.z(), UVPD);
			
		// Both R78 and R9ab can reuse G_U/V
		Eigen::Vector3f G_U = Eigen::Vector3f::Zero();
		Eigen::Vector3f G_V = Eigen::Vector3f::Zero();

		// Evaluate against all corners
		for (int32 i = 0; i < 2; i++)
		{
			for (int32 j = 0; j < 2; j++)
			{
				for (int32 k = 0; k < 2; k++)
				{
					int32 CornerIdx = Grid.GetCornerIndex(Voxel.ID.x() + i, Voxel.ID.y() + j, Voxel.ID.z() + k);

					Eigen::Vector3f J_c = UVPD[i * 4 + j * 2 + k].cwiseQuotient(VoxelExtent);

					Eigen::Vector2f UV(Region.SolvedUV[CornerIdx * 2 + 0], Region.SolvedUV[CornerIdx * 2 + 1]);
					G_U += UV.x() * J_c;
					G_V += UV.y() * J_c;
				}
			}
		}
	
		// Optional error data
		if (bCaptureError)
		{
			Data.SurfaceError += (G_U.cross(G_V) - Sample.Normal).squaredNorm();
		}
			
		// Forward, evaluate R78 energy terms
		Eigen::Vector3f R7 = Sample.Normal.cross(G_U) - G_V;
		Eigen::Vector3f R8 = -G_U + G_V.cross(Sample.Normal);
		
		// Forward, accumulated R9ab
		Eigen::Vector3f R9a;
		Eigen::Vector3f R9b;
			
		// R9ab temporaries
		Eigen::Vector3f U;
		Eigen::Vector3f V;
			
		// R9ab samples only run per area sample, any other form of sample biasing requires voronoi area normalization or equiv.
		bool bR9ab = Sample.Type == VEUV::ESampleType::Area;
		if (bR9ab)
		{
			R9a = Eigen::Vector3f::Zero();
			R9b = Eigen::Vector3f::Zero();
			
			// Project onto tangent plane
			G_U -= Sample.Normal * G_U.dot(Sample.Normal);
			G_V -= Sample.Normal * G_V.dot(Sample.Normal);

			// Orthonormalize
			Eigen::Vector3f OrthT1 = G_U.normalized();
			Eigen::Vector3f OrthT2 = (G_V - OrthT1 * G_V.dot(OrthT1)).normalized();

			// TODO: Why the ratio, there was a reason
			float Ratio = 1.0f;
			U = std::sqrt(Ratio) * OrthT1;
			V = std::sqrt(Ratio) * OrthT2;

			// Flip if needed
			if (U.cross(V).dot(Sample.Normal) < 0.0f)
			{
				V = -V;
			}
			
			// Accumulate all unknowns
			for (int32 i = 0; i < 2; i++)
			{
				for (int32 j = 0; j < 2; j++)
				{
					for (int32 k = 0; k < 2; k++)
					{
						int32 CornerIdx = Grid.GetCornerIndex(Voxel.ID.x() + i, Voxel.ID.y() + j, Voxel.ID.z() + k);

						Eigen::Vector3f J_c  = UVPD[i * 4 + j * 2 + k].cwiseQuotient(VoxelExtent);
						Eigen::Vector3f JxVc = J_c.cross(V);
						Eigen::Vector3f UxJc = U.cross(J_c);
						
						float SolvedU = Region.SolvedUV(CornerIdx * 2 + 0);
						float SolvedV = Region.SolvedUV(CornerIdx * 2 + 1);
						
						R9a += SolvedU * JxVc;
						R9b += SolvedV * UxJc;
					}
				}
			}
			
			R9a -= Ratio * Sample.Normal;
			R9b -= Ratio * Sample.Normal;
		}
		
		// Backwards propagation
		for (int32 i = 0; i < 2; i++)
		{
			for (int32 j = 0; j < 2; j++)
			{
				for (int32 k = 0; k < 2; k++)
				{
					int32 CornerIdx = Grid.GetCornerIndex(Voxel.ID.x() + i, Voxel.ID.y() + j, Voxel.ID.z() + k);

					Eigen::Vector3f J_c  = UVPD[i * 4 + j * 2 + k].cwiseQuotient(VoxelExtent);
					Eigen::Vector3f NxJc = Sample.Normal.cross(J_c);
					Eigen::Vector3f JxNc = J_c.cross(Sample.Normal);
					
					Data.G_R78[CornerIdx * 2 + 0] += NxJc.dot(R7) - J_c.dot(R8);
					Data.G_R78[CornerIdx * 2 + 1] += JxNc.dot(R8) - J_c.dot(R7);
					
					Data.T_R78 += NxJc.squaredNorm() + J_c.squaredNorm();
					Data.T_R78 += J_c.squaredNorm() + JxNc.squaredNorm();
					
					if (bR9ab)
					{
						Eigen::Vector3f JxVc = J_c.cross(V);
						Eigen::Vector3f UxJc = U.cross(J_c);
						
						Data.G_R9ab[CornerIdx * 2 + 0] += JxVc.dot(R9a);
						Data.G_R9ab[CornerIdx * 2 + 1] += UxJc.dot(R9b);
					
						Data.T_R9ab += JxVc.squaredNorm();
						Data.T_R9ab += UxJc.squaredNorm();
					}
				}
			}
		}
	});
	
	FImplicitGradients ImplicitGradients;
	ImplicitGradients.G_R78 = Eigen::VectorXf::Zero(Region.SolvedUV.size());
	ImplicitGradients.G_R9ab = Eigen::VectorXf::Zero(Region.SolvedUV.size());

	// Reduce task contexts
	for (const FImplicitGradients& Gradients : Tasks)
	{
		if (Gradients.G_R78.size())
		{
			ImplicitGradients += Gradients;
		}
	}
	
	return ImplicitGradients;
}

static float ComputeSampleResidual9(
	const VEUV::FVoxelGrid& Grid,
	const VEUV::FSolveRegion& Region,
	VEUV::FLocalSolveContext& LocalSolve,
	const VEUV::FVoxelData& Voxel,
	bool bCaptureError)
{
	Eigen::Vector3f VoxelExtent = Voxel.LogicalMax - Voxel.LogicalMin;
	
	// For R9 it's imperative that the spatial sample density correlates with area
	// Adaptive and complex samples are useful for conformity and orthorinality (R78),
	// but bias R9ab too much. So, just use area sampling.
	TArray<uint32> AreaSamples;
	AreaSamples.Reserve(Voxel.Samples.Num());
	
	// Filter all area samples
	for (int32 i = 0; i < Voxel.Samples.Num(); i++)
	{
		if (Voxel.Samples[i].Type == VEUV::ESampleType::Area)
		{
			AreaSamples.Add(i);
		}
	}

	TArray<VEUV::FSparseResidualRowControl> Controls;
	Controls.SetNumUninitialized(AreaSamples.Num());
	
	TArray<float> Errors;
	if (bCaptureError)
	{
		Errors.SetNumUninitialized(AreaSamples.Num());
	}
	
	// Preallocate control structures
	for (int32 i = 0; i < AreaSamples.Num(); i++)
	{
		Controls[i] = AllocateControl(LocalSolve.SparseResiduals, 8, 6);
	}
	
	// Computed per area sample
	ParallelFor(AreaSamples.Num(), [&](int32 SampleIndex)
	{
		const VEUV::FSampleData& Sample = Voxel.Samples[AreaSamples[SampleIndex]];
			
		Eigen::Vector3f NormPos = (Sample.Position - Voxel.LogicalMin).cwiseQuotient(VoxelExtent);

		Eigen::Vector3f G_U = Eigen::Vector3f::Zero();
		Eigen::Vector3f G_V = Eigen::Vector3f::Zero();

		Eigen::Vector3f UVPD[8];
		VEUV::Geometry::GetTrilinearPartialXYZDerivatives(NormPos.x(), NormPos.y(), NormPos.z(), UVPD);

		// Evaluate against all corners
		for (int32 i = 0; i < 2; i++)
		{
			for (int32 j = 0; j < 2; j++)
			{
				for (int32 k = 0; k < 2; k++)
				{
					int32 CornerIdx = Grid.GetCornerIndex(Voxel.ID.x() + i, Voxel.ID.y() + j, Voxel.ID.z() + k);

					Eigen::Vector3f J_c = UVPD[i * 4 + j * 2 + k].cwiseQuotient(VoxelExtent);

					Eigen::Vector2f UV(Region.SolvedUV[CornerIdx * 2 + 0], Region.SolvedUV[CornerIdx * 2 + 1]);
					G_U += UV.x() * J_c;
					G_V += UV.y() * J_c;
				}
			}
		}
		
		// Optional error data
		if (bCaptureError)
		{
			Errors[SampleIndex] = (G_U.cross(G_V) - Sample.Normal).squaredNorm();
		}

		// Project onto tangent plane
		G_U -= Sample.Normal * G_U.dot(Sample.Normal);
		G_V -= Sample.Normal * G_V.dot(Sample.Normal);

		// Orthonormalize
		Eigen::Vector3f OrthT1 = G_U.normalized();
		Eigen::Vector3f OrthT2 = (G_V - OrthT1 * G_V.dot(OrthT1)).normalized();

		// TODO: Why the ratio, there was a reason
		float Ratio = 1.0f;
		Eigen::Vector3f U = std::sqrt(Ratio) * OrthT1;
		Eigen::Vector3f V = std::sqrt(Ratio) * OrthT2;

		// Flip if needed
		if (U.cross(V).dot(Sample.Normal) < 0.0f)
		{
			V = -V;
		}

		VEUV::FSparseResidualRowControl& Control = Controls[SampleIndex];

		// Get rows
		VEUV::FSparseResidualRow& R9Ax = LocalSolve.SparseResiduals.Rows[Control.RowOffset + 0];
		VEUV::FSparseResidualRow& R9Ay = LocalSolve.SparseResiduals.Rows[Control.RowOffset + 1];
		VEUV::FSparseResidualRow& R9Az = LocalSolve.SparseResiduals.Rows[Control.RowOffset + 2];
		VEUV::FSparseResidualRow& R9Bx = LocalSolve.SparseResiduals.Rows[Control.RowOffset + 3];
		VEUV::FSparseResidualRow& R9By = LocalSolve.SparseResiduals.Rows[Control.RowOffset + 4];
		VEUV::FSparseResidualRow& R9Bz = LocalSolve.SparseResiduals.Rows[Control.RowOffset + 5];

		// R9ab targets are the normals
		R9Ax.Target = Ratio * Sample.Normal.x();
		R9Ay.Target = Ratio * Sample.Normal.y();
		R9Az.Target = Ratio * Sample.Normal.z();
		R9Bx.Target = Ratio * Sample.Normal.x();
		R9By.Target = Ratio * Sample.Normal.y();
		R9Bz.Target = Ratio * Sample.Normal.z();

		int32 IndexOffset = 0;

		// Accumulate all unknowns
		for (int32 i = 0; i < 2; i++)
		{
			for (int32 j = 0; j < 2; j++)
			{
				for (int32 k = 0; k < 2; k++)
				{
					int32 CornerIdx = Grid.GetCornerIndex(Voxel.ID.x() + i, Voxel.ID.y() + j, Voxel.ID.z() + k);

					Eigen::Vector3f J_c  = UVPD[i * 4 + j * 2 + k].cwiseQuotient(VoxelExtent);
					Eigen::Vector3f JxVc = J_c.cross(V);
					Eigen::Vector3f UxJc = U.cross(J_c);

					LocalSolve.SparseResiduals.Indices[Control.InfluenceOffset + IndexOffset] = CornerIdx;

					LocalSolve.SparseResiduals.JacobianResiduals[R9Ax.JacobianResidualOffset + IndexOffset * 2 + 0] = JxVc.x();
					LocalSolve.SparseResiduals.JacobianResiduals[R9Ax.JacobianResidualOffset + IndexOffset * 2 + 1] = 0;
					LocalSolve.SparseResiduals.JacobianResiduals[R9Ay.JacobianResidualOffset + IndexOffset * 2 + 0] = JxVc.y();
					LocalSolve.SparseResiduals.JacobianResiduals[R9Ay.JacobianResidualOffset + IndexOffset * 2 + 1] = 0;
					LocalSolve.SparseResiduals.JacobianResiduals[R9Az.JacobianResidualOffset + IndexOffset * 2 + 0] = JxVc.z();
					LocalSolve.SparseResiduals.JacobianResiduals[R9Az.JacobianResidualOffset + IndexOffset * 2 + 1] = 0;

					LocalSolve.SparseResiduals.JacobianResiduals[R9Bx.JacobianResidualOffset + IndexOffset * 2 + 0] = 0;
					LocalSolve.SparseResiduals.JacobianResiduals[R9Bx.JacobianResidualOffset + IndexOffset * 2 + 1] = UxJc.x();
					LocalSolve.SparseResiduals.JacobianResiduals[R9By.JacobianResidualOffset + IndexOffset * 2 + 0] = 0;
					LocalSolve.SparseResiduals.JacobianResiduals[R9By.JacobianResidualOffset + IndexOffset * 2 + 1] = UxJc.y();
					LocalSolve.SparseResiduals.JacobianResiduals[R9Bz.JacobianResidualOffset + IndexOffset * 2 + 0] = 0;
					LocalSolve.SparseResiduals.JacobianResiduals[R9Bz.JacobianResidualOffset + IndexOffset * 2 + 1] = UxJc.z();

					IndexOffset++;
				}
			}
		}

		check(IndexOffset == Control.InfluenceCount);
	});

	// TODO: Should be able to pre-sort this key indices
	SortArray(LocalSolve.SparseResiduals);
	
	float ErrorSum = 0.0f;
	for (float Error : Errors)
	{
		ErrorSum += Error;
	}
	
	return ErrorSum;
}

static void CreateCornerMappings(
	const VEUV::FVoxelGrid& Grid,
	const TSet<int32>& SolvedCornerIndices,
	VEUV::FLocalSolveContext& LocalSolve,
	const VEUV::FVoxelData& Voxel)
{
	// Voxel has been accepted, create all corner states for region solves
	for (int32 i = 0; i < 2; i++)
	{
		for (int32 j = 0; j < 2; j++)
		{
			for (int32 k = 0; k < 2; k++)
			{
				int32 CornerIdx = Grid.GetCornerIndex(Voxel.ID.x() + i, Voxel.ID.y() + j, Voxel.ID.z() + k);
				if (LocalSolve.CornerStates.Contains(CornerIdx))
				{
					continue;
				}

				// Create the corner state
				VEUV::FLocalCornerState State;
				State.bSolved = SolvedCornerIndices.Contains(CornerIdx);
				State.Mapping = State.bSolved ? CornerIdx : LocalSolve.LocalCornerCount++;
				LocalSolve.CornerStates.Add(CornerIdx, State);
			}
		}
	}
}

static void MarkCornersAsSolved(
	const VEUV::FVoxelGrid& Grid,
	TSet<int32>& SolvedCornerIndices,
	const VEUV::FVoxelData& Voxel)
{
	// Mark all corners as solved
	for (int32 i = 0; i < 2; i++)
	{
		for (int32 j = 0; j < 2; j++)
		{
			for (int32 k = 0; k < 2; k++)
			{
				SolvedCornerIndices.Add(Grid.GetCornerIndex(Voxel.ID.x() + i, Voxel.ID.y() + j, Voxel.ID.z() + k));
			}
		}
	}
}

static bool HasAnyUnsolvedCorners(
	const VEUV::FVoxelGrid& Grid,
	const VEUV::FLocalSolveContext& LocalSolve,
	const VEUV::FVoxelData& Voxel)
{
	for (int32 i = 0; i < 2; i++)
	{
		for (int32 j = 0; j < 2; j++)
		{
			for (int32 k = 0; k < 2; k++)
			{
				int32 CornerIdx = Grid.GetCornerIndex(Voxel.ID.x() + i, Voxel.ID.y() + j, Voxel.ID.z() + k);
				const VEUV::FLocalCornerState* State = LocalSolve.CornerStates.Find(CornerIdx);
				if (State && !State->bSolved)
				{
					return true;
				}
			}
		}
	}
	
	return false;
}

static void SolveLLSLocal(
	VEUV::FVoxelGrid& Grid,
	VEUV::FSolveRegion& Region,
	TSet<int32>& SolvedCornerIndices,
	const VEUV::FVoxelData& Voxel,
	const TSharedPtr<VEUV::FDebugCapture>& Capture)
{
	VEUV::FLocalSolveContext LocalSolve;

	// Preallocate the sparse residual states against the 3x3 solve region
	int32 NeighbourhoodSamples = 0;
	for (int32 z = -1; z < 2; z++)
	{
		for (int32 y = -1; y < 2; y++)
		{
			for (int32 x = -1; x < 2; x++)
			{
				Eigen::Vector3i ID = Voxel.ID + Eigen::Vector3i(x, y, z);
				
				// Bounds check
				if ((ID.array() < 0).any() ||
					ID.x() >= Grid.VoxelCount.X ||
					ID.y() >= Grid.VoxelCount.Y ||
					ID.z() >= Grid.VoxelCount.Z)
				{
					continue;
				}
				
				// Accumulate if allocated
				if (const int32* IdxPtr = Grid.VoxelIndexMap.Find(FIntVector(ID.x(), ID.y(), ID.z())))
				{
					NeighbourhoodSamples += Grid.Voxels[*IdxPtr].Samples.Num();
				}
			}
		}
	}
	
	// Preallocate with R78 influences and rows
	LocalSolve.SparseResiduals.Preallocate(NeighbourhoodSamples, 8, 6);
	
	float ErrorSum = 0;

	// Gather residuals from the 3x3x3 neighbourhood
	for (int32 z = -1; z < 2; z++)
	{
		for (int32 y = -1; y < 2; y++)
		{
			for (int32 x = -1; x < 2; x++)
			{
				Eigen::Vector3i NeighbourID = Voxel.ID + Eigen::Vector3i(x, y, z);

				// Bounds check
				if ((NeighbourID.array() < 0).any() ||
					NeighbourID.x() >= Grid.VoxelCount.X ||
					NeighbourID.y() >= Grid.VoxelCount.Y ||
					NeighbourID.z() >= Grid.VoxelCount.Z)
				{
					continue;
				}

				// Get index
				const int32* IdxPtr = Grid.VoxelIndexMap.Find(FIntVector(NeighbourID.x(), NeighbourID.y(), NeighbourID.z()));
				check(IdxPtr);

				// Create the corner mappings
				const VEUV::FVoxelData& Neighbour = Grid.Voxels[*IdxPtr];
				CreateCornerMappings(Grid, SolvedCornerIndices, LocalSolve, Neighbour);
				
				// If this is fully solved, just skip
				if (!HasAnyUnsolvedCorners(Grid, LocalSolve, Neighbour))
				{
					continue;
				}

				// Append all R78
				ErrorSum += ComputeSampleResidual78(Grid, Region, LocalSolve, Neighbour, Capture.IsValid());
			}
		}
	}

	if (Capture)
	{
		Capture->R78ErrorHistory.Add(ErrorSum);
	}
	
	// Anything to solve?
	if (LocalSolve.LocalCornerCount > 0)
	{
		if (!LocalSolve.SparseResiduals.Rows.IsEmpty())
		{
			// Create sparse set and scatter multiply
			FResidualMatrix Matrix = CreateResidualMatrix(LocalSolve.LocalCornerCount);
			MultiplyLocalResidualsWithGlobalScatter(LocalSolve.SparseResiduals, 0, Matrix);

			// Solve it
			Eigen::VectorXf LocalSolution = SolveFromResidualsInPlace(Grid, Region, LocalSolve, Matrix, LocalSolve.LocalCornerCount);

			// Inject the local solution back into the region, it's a substantially smaller problem space
			for (auto&& [GlobalIdx, State] : LocalSolve.CornerStates)
			{
				if (!State.bSolved)
				{
					Region.SolvedUV[GlobalIdx * 2 + 0] = LocalSolution[State.Mapping * 2 + 0];
					Region.SolvedUV[GlobalIdx * 2 + 1] = LocalSolution[State.Mapping * 2 + 1];
				}
			}
		}

		// Mark this voxel as solved
		MarkCornersAsSolved(Grid, SolvedCornerIndices, Voxel);
	}

	// Add index to solve region
	Region.VoxelIndices.Add(*Grid.VoxelIndexMap.Find(FIntVector(Voxel.ID.x(), Voxel.ID.y(), Voxel.ID.z())));
}

static void SeedCorner(
	VEUV::FVoxelGrid& Grid,
	VEUV::FSolveRegion& Region,
	TSet<int32>& SolvedCornerIndices,
	VEUV::FVoxelData& Voxel,
	int32 X, int32 Y, int32 Z,
	const Eigen::Vector2f& UV
	)
{
	int32 CornerIdx = Grid.GetCornerIndex(Voxel.ID.x() + X, Voxel.ID.y() + Y, Voxel.ID.z() + Z);
	Region.SolvedUV[CornerIdx * 2 + 0] = UV.x();
	Region.SolvedUV[CornerIdx * 2 + 1] = UV.y();
	SolvedCornerIndices.Add(CornerIdx);
}

static void SetAndSolveSeedVoxel(
	VEUV::FVoxelGrid& Grid,
	VEUV::FSolveRegion& Region,
	TSet<int32>& SolvedCornerIndices,
	VEUV::FChartTraversalContext& Flood,
	const TSharedPtr<VEUV::FDebugCapture>& Capture)
{
	int32 Candidate        = 0;
	int32 CandidateSamples = 0;

	// Lazy pick the most complex voxel as a seed
	for (int32 I = 0; I < Grid.Voxels.Num(); I++)
	{
		if (Grid.Voxels[I].Samples.Num() > CandidateSamples)
		{
			CandidateSamples = Grid.Voxels[I].Samples.Num();
			Candidate = I;
		}
	}

	// Set seed voxel
	VEUV::FVoxelData& Voxel = Grid.Voxels[Candidate];
	Grid.SeedVoxelIndex = Candidate;

	// Seed two corners to pin the initial scale, orientation and translation (i.e., break symmetry)
	// This is the basis that the rest of the solution implicitly uses
	SeedCorner(Grid, Region, SolvedCornerIndices, Voxel, 0, 0, 0, Eigen::Vector2f(0, 0));
	SeedCorner(Grid, Region, SolvedCornerIndices, Voxel, 1, 0, 0, Eigen::Vector2f(1, 0));

	// Solve the initial local state (i.e., remaining corners against those seeded corners)
	SolveLLSLocal(Grid, Region, SolvedCornerIndices, Voxel, Capture);

	// Mark as done
	Voxel.bVisited = true;
	Flood.Visited.Add(Candidate);
}

void VEUV::FSolver::SolveContinuousField78(FVoxelGrid& Grid, FSolveRegion& Region, const TSharedPtr<VEUV::FDebugCapture>& Capture)
{
	FChartTraversalContext Flood;
	
	// Reset solution
	Region.SolvedUV = Eigen::VectorXf::Zero(Grid.CornerAllocator * 2);

	// Assign and solve seed voxel
	TSet<int32> SolvedCornerIndices;
	SetAndSolveSeedVoxel(Grid, Region, SolvedCornerIndices, Flood, Capture);

	// Solve on each traversal against its pinned states
	while (Flood.Visited.Num() + Flood.Skipped.Num() < Grid.Voxels.Num())
	{
		FTraversalInfo Info = FCharting::TraverseLowestCut(Grid, Flood);
		if (Info.From == INDEX_NONE)
		{
			break;
		}

		// Solve progressive state
		FVoxelData& ToVoxel = Grid.Voxels[Info.To];
		SolveLLSLocal(Grid, Region, SolvedCornerIndices, ToVoxel, Capture);

		// Mark as visited
		ToVoxel.bVisited = true;
		Flood.Visited.Add(Info.To);
	}
}

static void SolveGlobalFieldHessianR9AB(VEUV::FVoxelGrid& Grid, VEUV::FSolveRegion& Region, const TSharedPtr<VEUV::FDebugCapture>& Capture)
{
	VEUV::FLocalSolveContext LocalSolve;
	LocalSolve.LocalCornerCount = Grid.CornerAllocator;

	// Count total samples for preallocation
	int32 TotalSamples = 0;
	for (int32 Idx : Region.VoxelIndices)
	{
		TotalSamples += Grid.Voxels[Idx].Samples.Num();
	}

	// Preallocate with R78 & R9ab influences and rows
	LocalSolve.SparseResiduals.Preallocate(TotalSamples * 2, 8, 6);

	// Within each voxel, append the R78 residuals
	// Note that these are invariant to the UV solution for global solves, so we can reuse them
	for (int32 Idx : Region.VoxelIndices)
	{
		ComputeSampleResidual78(Grid, Region, LocalSolve, Grid.Voxels[Idx], false);
	}

	// Create sparse and pre-multiply R78
	FResidualMatrix M_R78 = CreateResidualMatrix(LocalSolve.LocalCornerCount);
	MultiplyLocalResidualsWithGlobalScatter(LocalSolve.SparseResiduals, 0, M_R78);
	
	// Trace for energy norm
	float TraceR78 = M_R78.Hessian.trace();
	
	// Restore state for progressive solves
	VEUV::FSparseResidualArray::FSnapshot Snapshot = LocalSolve.SparseResiduals.Snapshot();
	
	// Standard scheduler
	VEUV::Schedulers::FAdam Scheduler;
	Scheduler.Init(LocalSolve.LocalCornerCount * 2);
	
	for (int32 Iteration = 0; Iteration < Grid.Config.Solver.GlobalIterations; Iteration++)
	{
		LocalSolve.SparseResiduals.Restore(Snapshot);

		// Within each voxel, append the R9ab residuals
		float ErrorSum = 0;
		for (int32 Idx : Region.VoxelIndices)
		{
			ErrorSum += ComputeSampleResidual9(Grid, Region, LocalSolve, Grid.Voxels[Idx], Capture.IsValid());
		}
		
		// Debug diagnostics
		if (Capture)
		{
			Capture->R9ErrorHistory.Add(ErrorSum);
		}

		// Create and construct separate R9ab hessian
		FResidualMatrix M_R9ab = CreateResidualMatrix(LocalSolve.LocalCornerCount);
		MultiplyLocalResidualsWithGlobalScatter(LocalSolve.SparseResiduals, Snapshot.ControlsCount, M_R9ab);
		
		// Safe R9ab trace
		float TraceR9ab = M_R9ab.Hessian.trace();
		if (TraceR9ab < FLT_EPSILON)
		{
			TraceR9ab = 1;
		}
		
		// R78 and R9ab have no canonical normalization, so, instead regularize the energies
		float TraceLambda = (TraceR78 / TraceR9ab) * Grid.Config.Solver.GlobalSolveR9abRegAlpha;
		
		// Combine both residuals with regularization
		FResidualMatrix M_Combined;
		M_Combined.Hessian = M_R78.Hessian + M_R9ab.Hessian * TraceLambda;
		M_Combined.G       = M_R78.G       + M_R9ab.G       * TraceLambda;
	
		// TODO: Regularize in outer once?
		RegularizeInPlace(Grid, Region, LocalSolve, M_Combined, LocalSolve.LocalCornerCount);
	
		// Evaluate gradient
		Eigen::VectorXf Gradient = M_Combined.Hessian * Region.SolvedUV - M_Combined.G;
	
		// Diagnostic
		if (Capture)
		{
			Capture->R9GradNormHistory.Add(Gradient.norm());
		}
	
		// Apply scheduled step
		Eigen::VectorXf Delta = Scheduler.Step(Gradient, Grid.Config.Solver.GlobalSolveLR);
		Region.SolvedUV -= Delta;
	}
}

static void SolveGlobalFieldImplicitR9AB(VEUV::FVoxelGrid& Grid, VEUV::FSolveRegion& Region, const TSharedPtr<VEUV::FDebugCapture>& Capture)
{
	// Standard scheduler
	VEUV::Schedulers::FAdam Scheduler;
	Scheduler.Init(Grid.CornerAllocator * 2);
	
	for (int32 Iteration = 0; Iteration < Grid.Config.Solver.GlobalIterations; Iteration++)
	{
		FImplicitGradients ImplicitGradients;
		ImplicitGradients.G_R78 = Eigen::VectorXf::Zero(Region.SolvedUV.size());
		ImplicitGradients.G_R9ab = Eigen::VectorXf::Zero(Region.SolvedUV.size());
		
		// Compute gradients of all voxels
		for (int32 Idx : Region.VoxelIndices)
		{
			ImplicitGradients += ImplicitGradientResidualR78_9ab(
				Grid,
				Region,
				Grid.Voxels[Idx],
				Capture.IsValid()
			);
		}
		
		// Debug diagnostics
		if (Capture)
		{
			Capture->R9ErrorHistory.Add(ImplicitGradients.SurfaceError);
		}

		// Safe R9ab trace
		if (ImplicitGradients.T_R9ab < FLT_EPSILON)
		{
			ImplicitGradients.T_R9ab = 1;
		}
		
		// R78 and R9ab have no canonical normalization, so, instead regularize the energies
		float TraceLambda = (ImplicitGradients.T_R78 / ImplicitGradients.T_R9ab) * Grid.Config.Solver.GlobalSolveR9abRegAlpha;
		
		// Combine both gradients with regularization
		Eigen::VectorXf Gradient = ImplicitGradients.G_R78 + ImplicitGradients.G_R9ab * TraceLambda;
	
		// Diagnostic
		if (Capture)
		{
			Capture->R9GradNormHistory.Add(Gradient.norm());
		}
	
		// Apply scheduled step
		Eigen::VectorXf Delta = Scheduler.Step(Gradient, Grid.Config.Solver.GlobalSolveLR);
		Region.SolvedUV -= Delta;
	}
}

void VEUV::FSolver::SolveGlobalField9AB(FVoxelGrid& Grid, FSolveRegion& Region, const TSharedPtr<VEUV::FDebugCapture>& Capture)
{
	// Solving for R78 is usually fine, it's global state doesn't change too much.
	// However, while we can "solve" for the R9ab global minimum, simply sweeping to
	// said minimum is incorrect since the gradient landscape changes drastically
	// along the sweep. So, we instead do some standard gradient descent to target.
	
	if (Grid.Config.Solver.bGlobalSolveGDFirstOrder)
	{
		SolveGlobalFieldImplicitR9AB(Grid, Region, Capture);
	}
	else
	{
		SolveGlobalFieldHessianR9AB(Grid, Region, Capture);
	}
}

void VEUV::FSolver::Normalize(const FVoxelGrid& Grid, FSolveRegion& Region)
{
	int32 CornerCount = Region.SolvedUV.size() / 2;
	
	// Active state mask
	TArray<bool> Mask;
	Mask.SetNumZeroed(CornerCount);
	
	for (int32 VoxelIdx : Region.VoxelIndices)
	{
		const FVoxelData& Voxel = Grid.Voxels[VoxelIdx];
		if (Voxel.Samples.IsEmpty())
		{
			continue;
		}

		// Mark all allocated corners
		for (int32 i = 0; i < 2; i++)
		{
			for (int32 j = 0; j < 2; j++)
			{
				for (int32 k = 0; k < 2; k++)
				{
					int32 CornerIdx = Grid.GetCornerIndex(Voxel.ID.x() + i, Voxel.ID.y() + j, Voxel.ID.z() + k);
					if (CornerIdx != INDEX_NONE && CornerIdx < CornerCount)
					{
						Mask[CornerIdx] = true;
					}
				}
			}
		}
	}

	float MinU = FLT_MAX, MaxU = -FLT_MAX;
	float MinV = FLT_MAX, MaxV = -FLT_MAX;

	// Min max the solution
	for (int32 i = 0; i < CornerCount; i++)
	{
		if (Mask[i])
		{
			MinU = std::min(MinU, Region.SolvedUV[i * 2 + 0]);
			MaxU = std::max(MaxU, Region.SolvedUV[i * 2 + 0]);
			MinV = std::min(MinV, Region.SolvedUV[i * 2 + 1]);
			MaxV = std::max(MaxV, Region.SolvedUV[i * 2 + 1]);
		}
	}

	float RangeU = MaxU - MinU;
	float RangeV = MaxV - MinV;
	
	// Ignore degenerate solutions
	if (RangeU < FLT_EPSILON || RangeV < FLT_EPSILON)
	{
		return;
	}

	// Keep normalization uniform,  important
	float MaxRange = FMath::Max(RangeU, RangeV);
	
	// Normalize all relevant states
	for (int32 i = 0; i < CornerCount; i++)
	{
		if (Mask[i])
		{
			Region.SolvedUV[i * 2 + 0] = (Region.SolvedUV[i * 2 + 0] - MinU) / MaxRange;
			Region.SolvedUV[i * 2 + 1] = (Region.SolvedUV[i * 2 + 1] - MinV) / MaxRange;
		}
		else
		{
			Region.SolvedUV[i * 2 + 0] = 0.0f;
			Region.SolvedUV[i * 2 + 1] = 0.0f;
		}
	}
}


