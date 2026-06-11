// Copyright Epic Games, Inc. All Rights Reserved.

#include "Operations/InpaintVertexValues.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "Solvers/MeshLinearization.h"
#include "Solvers/LaplacianMatrixAssembly.h"
#include "Solvers/Internal/QuadraticProgramming.h"
#include "Util/ProgressCancel.h"

using namespace UE::Geometry;

bool UE::Geometry::InpaintVertexValues(
	const FDynamicMesh3& InMesh,
	const int32 InNumChannels,
	TConstArrayView<int32> InFixedVertices,
	TConstArrayView<FInpaintVertexValueEntry> InFixedValues,
	const FInpaintVertexValuesOptions& InOptions,
	TArray<FInpaintVertexValueEntry>& OutValues)
{
	OutValues.Reset();
	if (InNumChannels < 1 || InFixedVertices.IsEmpty())
	{
		return false;
	}

	auto Cancelled = [&InOptions]()
	{
		return InOptions.Progress && InOptions.Progress->Cancelled();
	};

	// Compute linearization so we can store constraints at linearized indices
	constexpr bool bDoNotRemapBoundary = false;
	FVertexLinearization VtxLinearization(InMesh, bDoNotRemapBoundary);
	const TArray<int32>& ToMeshV = VtxLinearization.ToId();
	const TArray<int32>& ToIndex = VtxLinearization.ToIndex();
	const int32 NumVerts = VtxLinearization.NumVerts();

	// Map each fixed vertex ID to its row in the FixedValues matrix (its position within FixedVertices),
	// and record the corresponding linearized row index for the solver.
	const int32 NumFixed = InFixedVertices.Num();
	
	TMap<int32, int32> VertexToFixedRow;
	VertexToFixedRow.Reserve(NumFixed);
	TArray<int> FixedIndices;
	FixedIndices.Reserve(NumFixed);
	
	for (int32 Row = 0; Row < NumFixed; ++Row)
	{
		const int32 VertexID = InFixedVertices[Row];
		if (!ensure(InMesh.IsVertex(VertexID) && ToIndex.IsValidIndex(VertexID)))
		{
			return false;
		}
		VertexToFixedRow.Add(VertexID, Row);
		FixedIndices.Add(ToIndex[VertexID]);
	}

	// Assemble the sparse matrix of known values: NumFixed rows (one per fixed vertex) by NumChannels columns.
	FSparseMatrixD FixedValuesMatrix;
	FixedValuesMatrix.resize(NumFixed, InNumChannels);
	
	{
		const int32 NumFixedValues = InFixedValues.Num();
		
		std::vector<Eigen::Triplet<FSparseMatrixD::Scalar>> Triplets;
		Triplets.reserve(NumFixedValues);
		
		for (const FInpaintVertexValueEntry& Entry : InFixedValues)
		{
			const int32* RowPtr = VertexToFixedRow.Find(Entry.VertexID);
			if (!ensure(RowPtr != nullptr) || !ensure(Entry.Channel >= 0 && Entry.Channel < InNumChannels))
			{
				continue;
			}
			Triplets.emplace_back(*RowPtr, Entry.Channel, Entry.Value);
		}
		
		FixedValuesMatrix.setFromTriplets(Triplets.begin(), Triplets.end());
	}

	if (Cancelled())
	{
		return false;
	}

	// Construct the cotangent Laplacian (L) and the Voronoi-mass-weighted Laplacian (M^-1*L).
	FEigenSparseMatrixAssembler CotangentAssembler(NumVerts, NumVerts);
	FEigenSparseMatrixAssembler LaplacianAssembler(NumVerts, NumVerts);

	if (InOptions.bUseIntrinsicLaplacian)
	{
		MeshDeformation::ConstructFullIDTCotangentLaplacian<double>(InMesh, VtxLinearization, CotangentAssembler,
			MeshDeformation::ECotangentWeightMode::Default,
			MeshDeformation::ECotangentAreaMode::NoArea);

		MeshDeformation::ConstructFullIDTCotangentLaplacian<double>(InMesh, VtxLinearization, LaplacianAssembler,
			MeshDeformation::ECotangentWeightMode::Default,
			MeshDeformation::ECotangentAreaMode::VoronoiArea);
	}
	else
	{
		MeshDeformation::ConstructFullCotangentLaplacian<double>(InMesh, VtxLinearization, CotangentAssembler,
			MeshDeformation::ECotangentWeightMode::Default,
			MeshDeformation::ECotangentAreaMode::NoArea);

		MeshDeformation::ConstructFullCotangentLaplacian<double>(InMesh, VtxLinearization, LaplacianAssembler,
			MeshDeformation::ECotangentWeightMode::Default,
			MeshDeformation::ECotangentAreaMode::VoronoiArea);
	}

	FSparseMatrixD CotangentMatrix, MassCotangentMatrix;
	CotangentAssembler.ExtractResult(CotangentMatrix);
	LaplacianAssembler.ExtractResult(MassCotangentMatrix);

	if (Cancelled())
	{
		return false;
	}

	// Energy Q = -L + L*(M^-1*L)
	FSparseMatrixD Energy = -1 * CotangentMatrix + CotangentMatrix * MassCotangentMatrix;

	// Solve the QP with the fixed constraints, requesting only the variable (non-fixed) rows of the solution.
	FQuadraticProgramming QP(&Energy, nullptr);
	QP.SetEnableParallelization(InOptions.bUseParallel);
	if (!QP.SetFixedConstraints(&FixedIndices, &FixedValuesMatrix) || !QP.PreFactorize())
	{
		return false;
	}

	constexpr bool bVariablesOnly = true;
	FSparseMatrixD SolvedValues;
	if (!QP.Solve(SolvedValues, bVariablesOnly, KINDA_SMALL_NUMBER) || Cancelled())
	{
		return false;
	}

	const TArray<int> VariableRows = QP.GetVariableRowIndices();
	checkSlow((VariableRows.Num() + FixedIndices.Num()) == Energy.rows());

	// Transpose so each column holds all channels for a single (variable) vertex: iterating columns of a
	// column-major matrix is efficient, iterating rows is not.
	const FSparseMatrixD SolvedTransposed = SolvedValues.transpose();
	OutValues.Reserve(static_cast<int32>(SolvedTransposed.nonZeros()));
	
	for (int32 ColIdx = 0; ColIdx < SolvedTransposed.outerSize(); ++ColIdx)
	{
		const int32 VertexIDLinearized = VariableRows[ColIdx];	// linearized vertex ID (matrix row) of this variable
		const int32 VertexID = ToMeshV[VertexIDLinearized];
		for (FSparseMatrixD::InnerIterator Itr(SolvedTransposed, ColIdx); Itr; ++Itr)
		{
			FInpaintVertexValueEntry& Out = OutValues.AddDefaulted_GetRef();
			Out.VertexID = VertexID;
			Out.Channel = static_cast<int32>(Itr.row());
			Out.Value = Itr.value();
		}
	}

	return true;
}
