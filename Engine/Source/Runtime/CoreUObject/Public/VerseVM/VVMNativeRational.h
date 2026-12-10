// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringFwd.h"
#include "HAL/Platform.h"
#include "Serialization/StructuredArchive.h"
#include "Templates/TypeHash.h"
#include "UObject/StructOpsTypeTraits.h"
#include "VVMNativeRational.generated.h"

struct FNormalizedVerseRational;

// Used to represent integer rational numbers in Verse.
USTRUCT()
struct FVerseRational
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = Rational)
	int64 Numerator{0};

	UPROPERTY(EditAnywhere, Category = Rational)
	int64 Denominator{1};

	COREUOBJECT_API FNormalizedVerseRational ReduceAndNormalizeSigns() const;

	// Appends the reduced rational as the VerseVM prints its unbounded rationals: N, or N/D with D > 1.
	// A malformed rational with a zero denominator is appended as written, N/0.
	COREUOBJECT_API void AppendToString(FUtf8StringBuilderBase& Builder) const;

	friend bool operator==(const FVerseRational& A, const FVerseRational& B);

	friend uint32 GetTypeHash(const FVerseRational& R);

	friend void operator<<(FStructuredArchive::FSlot Slot, FVerseRational& R)
	{
		FStructuredArchive::FRecord Record = Slot.EnterRecord();
		FStructuredArchive::FSlot NumeratorField = Record.EnterField(TEXT("Numerator"));
		NumeratorField << R.Numerator;
		FStructuredArchive::FSlot DenominatorField = Record.EnterField(TEXT("Denominator"));
		DenominatorField << R.Denominator;
	}
};

template <>
struct TStructOpsTypeTraits<FVerseRational> : public TStructOpsTypeTraitsBase2<FVerseRational>
{
	enum
	{
		WithIdenticalViaEquality = true
	};
};

/**
 * A normalized rational number that is already in its simplest form and can be directly ordered and compared for equality
 */
struct FNormalizedVerseRational
{
	/** Default construction to 0 */
	FNormalizedVerseRational()
		: Numerator(0)
		, Denominator(1)
	{
	}

	/** Construction from any rational */
	FNormalizedVerseRational(const FVerseRational& InRational)
	{
		*this = InRational.ReduceAndNormalizeSigns();
	}

	/** Construction from explicit numerator and denominator */
	FNormalizedVerseRational(int64 InNumerator, int64 InDenominator = 1)
	{
		*this = FVerseRational{InNumerator, InDenominator}
					.ReduceAndNormalizeSigns();
	}

	FNormalizedVerseRational(const FNormalizedVerseRational&) = default;
	FNormalizedVerseRational& operator=(const FNormalizedVerseRational&) = default;

	FNormalizedVerseRational(FNormalizedVerseRational&&) = default;
	FNormalizedVerseRational& operator=(FNormalizedVerseRational&&) = default;

	/** Implicit conversion to a non-normalized rational */
	operator FVerseRational() const
	{
		return FVerseRational{Numerator, Denominator};
	}

	friend uint32 GetTypeHash(const FNormalizedVerseRational& R)
	{
		// Make sure that integers hash the same whether represented as an int64 or a FVerseRational.
		const uint32 NumeratorHash = GetTypeHash(R.Numerator);
		return R.Denominator == 1
				 ? NumeratorHash
				 : HashCombineFast(NumeratorHash, GetTypeHash(R.Denominator));
	}

	friend bool operator==(const FNormalizedVerseRational& A, const FNormalizedVerseRational& B) { return A.Numerator == B.Numerator && A.Denominator == B.Denominator; }
	friend bool operator!=(const FNormalizedVerseRational& A, const FNormalizedVerseRational& B) { return !(A == B); }
	friend COREUOBJECT_API bool operator<(const FNormalizedVerseRational& A, const FNormalizedVerseRational& B);
	friend bool operator<=(const FNormalizedVerseRational& A, const FNormalizedVerseRational& B) { return !(B < A); }
	friend bool operator>(const FNormalizedVerseRational& A, const FNormalizedVerseRational& B) { return B < A; }
	friend bool operator>=(const FNormalizedVerseRational& A, const FNormalizedVerseRational& B) { return !(A < B); }

private:
	// FVerseRational::ReduceAndNormalizeSigns is allowed to construct these directly
	friend FNormalizedVerseRational FVerseRational::ReduceAndNormalizeSigns() const;

	int64 Numerator;

	int64 Denominator;
};

inline bool operator==(const FVerseRational& A, const FVerseRational& B)
{
	return A.ReduceAndNormalizeSigns() == B.ReduceAndNormalizeSigns();
}

inline uint32 GetTypeHash(const FVerseRational& R)
{
	return GetTypeHash(R.ReduceAndNormalizeSigns());
}
