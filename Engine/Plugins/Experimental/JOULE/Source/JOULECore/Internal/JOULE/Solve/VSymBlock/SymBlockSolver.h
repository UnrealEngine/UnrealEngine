// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

namespace JOULE
{
	class FSymBlockSolver
	{
	public:
		virtual ~FSymBlockSolver() = default;

		virtual bool Factor(int32 N, int32 Nnz, const int32* Rp, const int32* Col, const double* HdVal) = 0;
		
		virtual bool Solve(const double* NegG, double* D) = 0;

		virtual const char* Name() const = 0;
	};
}
