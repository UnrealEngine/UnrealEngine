// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"

namespace Audio
{
	// Cyclic Jacobi eigen-decomposition of a symmetric N x N row-major matrix, for small setup-time matrices. On return
	// InOutMatrix is diagonal (eigenvalues, unsorted) and OutEigenvectors holds the eigenvectors as columns, so the input is
	// V * diag * V^T. Returns false if it hit the sweep limit, leaving an approximate result.
	AUDIOCHANNELAGNOSTICCORE_API bool JacobiEigenDecompose(TArrayView<double> InOutMatrix, const int32 N, TArrayView<double> OutEigenvectors);
}
