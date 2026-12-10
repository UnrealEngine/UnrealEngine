// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseVM/VVMNativeRational.h"

#include "Misc/StringBuilder.h"

FNormalizedVerseRational FVerseRational::ReduceAndNormalizeSigns() const
{
	int64 A = Numerator;
	int64 B = Denominator;
	while (B)
	{
		// INT64_MIN % -1 overflows.
		int64 Remainder = B == -1 ? 0 : A % B;
		A = B;
		B = Remainder;
	}

	// Avoid overflow dividing INT64_MIN / -1.
	if ((Numerator == INT64_MIN || Denominator == INT64_MIN) && A == -1)
	{
		A = 1;
	}

	// 0/0 is representable, but malformed. Avoid divide by zero.
	if (A == 0)
	{
		A = 1;
	}

	FNormalizedVerseRational Result;
	Result.Numerator = Numerator / A;
	Result.Denominator = Denominator / A;

	if (Result.Denominator < 0 && Result.Numerator != INT64_MIN && Result.Denominator != INT64_MIN)
	{
		Result.Numerator = -Result.Numerator;
		Result.Denominator = -Result.Denominator;
	}

	return Result;
}

void FVerseRational::AppendToString(FUtf8StringBuilderBase& Builder) const
{
	// A zero denominator is malformed; reducing it is meaningless, so it is printed as written.
	if (Denominator == 0)
	{
		Builder << Numerator;
		Builder << UTF8TEXT("/0");
		return;
	}

	const FVerseRational ReducedR = ReduceAndNormalizeSigns();
	if (ReducedR.Denominator > 0)
	{
		Builder << ReducedR.Numerator;
		if (ReducedR.Numerator != 0 && ReducedR.Denominator != 1)
		{
			Builder << UTF8TEXT('/');
			Builder << ReducedR.Denominator;
		}
	}
	// Reduction leaves the denominator negative only when exactly one term is INT64_MIN, whose negation doesn't fit in an int64.
	// Print the negated terms anyway, matching the VerseVM's unbounded rationals.
	else if (ReducedR.Numerator == INT64_MIN)
	{
		Builder << UTF8TEXT("9223372036854775808");
		if (ReducedR.Denominator != -1)
		{
			Builder << UTF8TEXT('/');
			Builder << -ReducedR.Denominator;
		}
	}
	else
	{
		// ReduceAndNormalizeSigns leaves the denominator negative only when negating a term would overflow, i.e. when a term is INT64_MIN,
		// and the numerator isn't INT64_MIN. A numerator with magnitude less than 2^63 over 2^63 is a proper fraction, so the denominator is always printed.
		check(ReducedR.Denominator == INT64_MIN);
		Builder << -ReducedR.Numerator;
		Builder << UTF8TEXT("/9223372036854775808");
	}
}

// Compares A/B with C/D for B, D > 0 without multiplying, so the terms can't overflow: compare the integer parts, then the fractional
// parts by comparing their reciprocals, which inverts the comparison. Each step is a step of Euclid's algorithm, so it terminates.
static int32 CompareMagnitudes(uint64 A, uint64 B, uint64 C, uint64 D)
{
	while (true)
	{
		const uint64 QuotientA = A / B;
		const uint64 QuotientC = C / D;
		if (QuotientA != QuotientC)
		{
			return QuotientA < QuotientC ? -1 : 1;
		}

		const uint64 RemainderA = A % B;
		const uint64 RemainderC = C % D;
		if (RemainderA == 0 || RemainderC == 0)
		{
			return (RemainderA != 0) - (RemainderC != 0);
		}

		// RemainderA/B < RemainderC/D iff D/RemainderC < B/RemainderA.
		const uint64 NextC = B;
		A = D;
		B = RemainderC;
		C = NextC;
		D = RemainderA;
	}
}

// The magnitude of INT64_MIN doesn't fit in an int64.
static uint64 Magnitude(int64 Value)
{
	return Value < 0 ? uint64(0) - uint64(Value) : uint64(Value);
}

bool operator<(const FNormalizedVerseRational& A, const FNormalizedVerseRational& B)
{
	// A malformed zero denominator has no order.
	if (A.Denominator == 0 || B.Denominator == 0)
	{
		return false;
	}

	const bool bNegativeA = A.Numerator != 0 && (A.Numerator < 0) != (A.Denominator < 0);
	const bool bNegativeB = B.Numerator != 0 && (B.Numerator < 0) != (B.Denominator < 0);
	if (bNegativeA != bNegativeB)
	{
		return bNegativeA;
	}

	const int32 Compare = CompareMagnitudes(Magnitude(A.Numerator), Magnitude(A.Denominator), Magnitude(B.Numerator), Magnitude(B.Denominator));
	return bNegativeA ? Compare > 0 : Compare < 0;
}
