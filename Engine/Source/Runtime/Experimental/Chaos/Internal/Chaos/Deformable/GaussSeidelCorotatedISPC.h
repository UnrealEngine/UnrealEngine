// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/ArrayView.h"

namespace Chaos::Softs
{
	/**
	 * The GS corotated ISPC path's 3x3 SVD F = U diag(Sigma) V^T (det U = det V = 1, only Sigma[2] may be negative) and rotation R = U V^T,
	 * for tests and benchmarks. All matrices are row-major, 9 floats each; Sigma has 3 floats per matrix. Empty outputs are skipped.
	 * Returns false and writes nothing when ISPC is not available.
	 */
	CHAOS_API bool ComputeGSCorotatedSVDISPC(
		TConstArrayView<float> RowMajorFs,
		TArrayView<float> OutRowMajorU,
		TArrayView<float> OutSigma,
		TArrayView<float> OutRowMajorV,
		TArrayView<float> OutRowMajorRotations);
}
