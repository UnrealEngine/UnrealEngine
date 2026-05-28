// Copyright Epic Games, Inc. All Rights Reserved.
#include "Core/BloomFilter.h"

namespace BuildPatchServices
{
	FBloomFilter::FBloomFilter()
	{
		// Initialize to one row just so Insert/MaybeContains don't crash
		Rows.SetNumZeroed(1);
	}

	void FBloomFilter::Resize(int64 NumEntries)
	{
		int64 TargetNumRows = ((NumEntries + ColumnCount - 1) / ColumnCount) * TargetBitsPerEntry;

		// Clamp to desired range
		int64 NumRows = FMath::Clamp<int64>(TargetNumRows, 1, MaxRowCount);
		Rows.Empty(NumRows);
		Rows.SetNumZeroed(NumRows);
	}
}
