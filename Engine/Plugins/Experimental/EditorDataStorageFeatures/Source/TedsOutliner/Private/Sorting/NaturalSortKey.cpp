// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Sorting/NaturalSortKey.h"

#include "Containers/StringView.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Char.h"
#include "Misc/StringBuilder.h"

namespace UE::Editor::DataStorage
{
	namespace Private
	{
		// A value lower than any printable character so letters/symbols following a digit run still sort after the sentinel,
		// and leading-zero counts written as trailing bytes can never collide with following characters.
		constexpr TCHAR NaturalSortDigitSentinel = static_cast<TCHAR>(0x01);

		// Width of the digit-count fields in TCHARs.
		constexpr int32 DigitLengthBytes = 2;
		constexpr int32 DigitLengthMax = 0xFFFF;

		// Per-digit-run encoding overhead: sentinel (1) + SignificantLen field (DigitLengthBytes) + LeadingZeros field (DigitLengthBytes).
		constexpr int32 DigitRunEncodeOverhead = 1 + DigitLengthBytes * 2;
	}

	void AppendNaturalSortKey(FStringBuilderBase& Out, FStringView Label)
	{
		using namespace Private;

		int32 Index = 0;
		while (Index < Label.Len())
		{
			const TCHAR Char = Label[Index];

			if (Char == TEXT('_'))
			{
				++Index;
				continue;
			}

			if (FChar::IsDigit(Char))
			{
				const int32 RunStart = Index;
				while (Index < Label.Len() && FChar::IsDigit(Label[Index]))
				{
					++Index;
				}

				// Strip leading zeros so the encoded length reflects numeric magnitude, not raw digit count. 
				// Keep at least one digit so an all-zero run like "000" still encodes as "0" with two leading zeros counted separately.
				int32 SignificantStart = RunStart;
				while (SignificantStart < Index - 1 && Label[SignificantStart] == TEXT('0'))
				{
					++SignificantStart;
				}

				const int32 SignificantLen = FMath::Min(Index - SignificantStart, DigitLengthMax);
				const int32 LeadingZeros = FMath::Min(SignificantStart - RunStart, DigitLengthMax);

				// Unlike FString::AppendChar, FStringBuilderBase::AppendChar copies the character unconditionally,
				// so a 0x00 hi-byte (SignificantLen/LeadingZeros are almost always small) is safe to append directly.
				Out.AppendChar(NaturalSortDigitSentinel);
				Out.AppendChar(static_cast<TCHAR>((SignificantLen >> 8) & 0xFF));
				Out.AppendChar(static_cast<TCHAR>(SignificantLen & 0xFF));
				Out.Append(Label.GetData() + SignificantStart, Index - SignificantStart);
				// Leading-zero count as a tiebreaker: when two numbers are numerically
				// equal ("2" and "02"), the one with fewer leading zeros sorts first.
				Out.AppendChar(static_cast<TCHAR>((LeadingZeros >> 8) & 0xFF));
				Out.AppendChar(static_cast<TCHAR>(LeadingZeros & 0xFF));
				continue;
			}

			Out.AppendChar(FChar::ToLower(Char));
			++Index;
		}
	}

	FString BuildNaturalSortKey(FStringView Label)
	{
		TStringBuilder<256> Key;
		AppendNaturalSortKey(Key, Label);

		// Case-sensitive suffix: appending the raw label makes byte-wise compare deterministic for labels that case-fold to the same natural-order key. 
		// Without this, Algo::StableSort preserves whatever input order tied rows arrived in, which looks arbitrary to users.
		//
		// Separator is 0x00. It must sort below every byte that can appear in a natural-order continuation,
		// most notably the 0x01 digit-run sentinel, 
		// so that a label like "Actor" still sorts before "Actor2" 
		// (the shorter-natural side's separator beats the longer's digit-run sentinel at the same byte position). 
		// 0x00 is safe despite being a C-string terminator because the key is only ever consumed by CompareNaturalSortKeys (length-aware)
		// and by TSortStringView in the prefix path (length-aware via View.Len()); 
		// FString's own strcmp-based comparators must not be used on keys produced here.
		Key.AppendChar(static_cast<TCHAR>(0x00));
		Key.Append(Label);

		return FString(Key.ToView());
	}

	int32 CompareNaturalSortKeys(FStringView A, FStringView B)
	{
		const int32 MinLen = FMath::Min(A.Len(), B.Len());
		for (int32 Index = 0; Index < MinLen; ++Index)
		{
			if (A[Index] != B[Index])
			{
				return static_cast<int32>(A[Index]) - static_cast<int32>(B[Index]);
			}
		}
		return A.Len() - B.Len();
	}
}
