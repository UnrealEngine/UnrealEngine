// Copyright Epic Games, Inc. All Rights Reserved.

#include "ArtifactSemver.h"

#include "Algo/AllOf.h"
#include "Misc/CString.h"
#include "String/ParseTokens.h"

namespace UE::ArtifactDownloadManager
{
namespace SemverPrivate
{
/** Semver allows ASCII only. FChar checks below rely on it. */
bool IsAscii(const FStringView Text)
{
	return FCString::IsPureAnsi(Text.GetData(), Text.Len());
}

bool IsNumeric(const FStringView Text)
{
	return !Text.IsEmpty() && Algo::AllOf(Text, &FChar::IsDigit);
}

bool IsIdentifierChar(const TCHAR Char)
{
	return FChar::IsAlnum(Char) || Char == TEXT('-');
}

/** Digits only, no leading zero, fits in int32. */
bool ParseNumber(const FStringView Text, int32& OutNumber)
{
	if (!IsNumeric(Text) || (Text.Len() > 1 && Text[0] == TEXT('0')))
	{
		return false;
	}
	// Engine string-to-int calls do not report overflow.
	int64 Value = 0;
	for (const TCHAR Char : Text)
	{
		Value = Value * 10 + (Char - TEXT('0'));
		if (Value > MAX_int32)
		{
			return false;
		}
	}
	OutNumber = static_cast<int32>(Value);
	return true;
}

/** Dot-separated, non-empty identifiers. Numeric ones have no leading zero when bCheckLeadingZeros. */
bool ParseIdentifiers(const FStringView Text, const bool bCheckLeadingZeros, TArray<FString>& OutIdentifiers)
{
	TArray<FStringView, TInlineAllocator<8>> Identifiers;
	UE::String::ParseTokens(Text, TEXT('.'), Identifiers);

	OutIdentifiers.Reset();
	for (const FStringView Identifier : Identifiers)
	{
		if (Identifier.IsEmpty() || !Algo::AllOf(Identifier, &IsIdentifierChar))
		{
			return false;
		}
		if (bCheckLeadingZeros && IsNumeric(Identifier) && Identifier.Len() > 1 && Identifier[0] == TEXT('0'))
		{
			return false;
		}
		OutIdentifiers.Emplace(Identifier);
	}
	return true;
}

int32 CompareIdentifiers(const FString& A, const FString& B)
{
	const bool bANumeric = IsNumeric(A);
	const bool bBNumeric = IsNumeric(B);
	if (bANumeric && bBNumeric)
	{
		// No leading zeros, so the longer one is larger.
		if (A.Len() != B.Len())
		{
			return A.Len() < B.Len() ? -1 : 1;
		}
		return FCString::Strcmp(*A, *B);
	}
	if (bANumeric != bBNumeric)
	{
		// Numeric identifiers order below alphanumeric ones.
		return bANumeric ? -1 : 1;
	}
	return FCString::Strcmp(*A, *B);
}

int32 CompareNumbers(const int32 A, const int32 B)
{
	return A < B ? -1 : (A > B ? 1 : 0);
}

bool HasSameCore(const FSemver& A, const FSemver& B)
{
	return A.Major == B.Major && A.Minor == B.Minor && A.Patch == B.Patch;
}

/** Lowest version of MAJOR.MINOR.PATCH, below all its pre-releases. */
[[nodiscard]] FSemver MakeLowestOf(const int32 Major, const int32 Minor, const int32 Patch)
{
	FSemver Version;
	Version.Major = Major;
	Version.Minor = Minor;
	Version.Patch = Patch;
	Version.PreRelease.Add(TEXT("0"));
	return Version;
}
} // namespace SemverPrivate

bool FSemver::Parse(const FStringView Text, FSemver& OutVersion)
{
	using namespace SemverPrivate;

	if (Text.IsEmpty() || Text.Len() > MaxSemverLength || !IsAscii(Text))
	{
		return false;
	}

	FSemver Version;
	FStringView Rest = Text;

	int32 PlusIndex = INDEX_NONE;
	if (Rest.FindChar(TEXT('+'), PlusIndex))
	{
		TArray<FString> BuildIdentifiers;
		const FStringView BuildText = Rest.RightChop(PlusIndex + 1);
		if (!ParseIdentifiers(BuildText, false, BuildIdentifiers))
		{
			return false;
		}
		Version.Build = FString(BuildText);
		Rest = Rest.Left(PlusIndex);
	}

	int32 DashIndex = INDEX_NONE;
	if (Rest.FindChar(TEXT('-'), DashIndex))
	{
		if (!ParseIdentifiers(Rest.RightChop(DashIndex + 1), true, Version.PreRelease))
		{
			return false;
		}
		Rest = Rest.Left(DashIndex);
	}

	int32 FirstDot = INDEX_NONE;
	int32 LastDot = INDEX_NONE;
	if (!Rest.FindChar(TEXT('.'), FirstDot) || !Rest.FindLastChar(TEXT('.'), LastDot) || FirstDot == LastDot)
	{
		return false;
	}
	const FStringView MinorText = Rest.Mid(FirstDot + 1, LastDot - FirstDot - 1);
	if (!ParseNumber(Rest.Left(FirstDot), Version.Major) || !ParseNumber(MinorText, Version.Minor)
	    || !ParseNumber(Rest.RightChop(LastDot + 1), Version.Patch))
	{
		return false;
	}

	OutVersion = MoveTemp(Version);
	return true;
}

int32 FSemver::Compare(const FSemver& Other) const
{
	using namespace SemverPrivate;

	if (const int32 Result = CompareNumbers(Major, Other.Major))
	{
		return Result;
	}
	if (const int32 Result = CompareNumbers(Minor, Other.Minor))
	{
		return Result;
	}
	if (const int32 Result = CompareNumbers(Patch, Other.Patch))
	{
		return Result;
	}

	// A pre-release orders below its release.
	if (PreRelease.IsEmpty() && Other.PreRelease.IsEmpty())
	{
		return 0;
	}
	if (PreRelease.IsEmpty() || Other.PreRelease.IsEmpty())
	{
		return PreRelease.IsEmpty() ? 1 : -1;
	}

	const int32 CommonCount = FMath::Min(PreRelease.Num(), Other.PreRelease.Num());
	for (int32 Index = 0; Index < CommonCount; ++Index)
	{
		if (const int32 Result = CompareIdentifiers(PreRelease[Index], Other.PreRelease[Index]))
		{
			return Result < 0 ? -1 : 1;
		}
	}
	return CompareNumbers(PreRelease.Num(), Other.PreRelease.Num());
}

FString FSemver::ToString() const
{
	FString Result = FString::Printf(TEXT("%d.%d.%d"), Major, Minor, Patch);
	if (!PreRelease.IsEmpty())
	{
		Result += TEXT("-") + FString::Join(PreRelease, TEXT("."));
	}
	if (!Build.IsEmpty())
	{
		Result += TEXT("+") + Build;
	}
	return Result;
}

bool FSemverRange::Parse(const FStringView Text, FSemverRange& OutRange)
{
	if (Text.IsEmpty() || Text.Len() > MaxSemverLength || !SemverPrivate::IsAscii(Text))
	{
		return false;
	}

	TArray<FStringView, TInlineAllocator<4>> SetTexts;
	UE::String::ParseTokens(Text, TEXTVIEW("||"), SetTexts);

	FSemverRange Range;
	for (const FStringView SetText : SetTexts)
	{
		if (!ParseComparatorSet(SetText, Range.ComparatorSets.AddDefaulted_GetRef()))
		{
			return false;
		}
	}

	OutRange = MoveTemp(Range);
	return true;
}

bool FSemverRange::ParseComparatorSet(const FStringView Text, TArray<FComparator>& OutSet)
{
	TArray<FStringView, TInlineAllocator<4>> Tokens;
	UE::String::ParseTokens(Text, TEXT(' '), Tokens, UE::String::EParseTokensOptions::SkipEmpty);

	for (const FStringView Token : Tokens)
	{
		if (!ParseComparator(Token, OutSet))
		{
			return false;
		}
	}
	return !OutSet.IsEmpty();
}

bool FSemverRange::ParseComparator(const FStringView Text, TArray<FComparator>& OutSet)
{
	using namespace SemverPrivate;

	struct FPrefix
	{
		const TCHAR* Text;
		EOperator Operator;
	};

	// Two-character prefixes first.
	static const FPrefix Prefixes[] = {
		{ TEXT(">="), EOperator::GreaterOrEqual },
        { TEXT("<="), EOperator::LessOrEqual    },
		{ TEXT(">"),  EOperator::Greater        },
        { TEXT("<"),  EOperator::Less           },
		{ TEXT("="),  EOperator::Equal          },
	};

	if (Text.StartsWith(TEXT('^')) || Text.StartsWith(TEXT('~')))
	{
		const bool bCaret = Text[0] == TEXT('^');
		FSemver Lower;
		if (!FSemver::Parse(Text.RightChop(1), Lower))
		{
			return false;
		}

		FSemver Upper;
		if (bCaret && Lower.Major > 0)
		{
			if (Lower.Major == MAX_int32)
			{
				return false;
			}
			Upper = MakeLowestOf(Lower.Major + 1, 0, 0);
		}
		else if (!bCaret || Lower.Minor > 0)
		{
			if (Lower.Minor == MAX_int32)
			{
				return false;
			}
			Upper = MakeLowestOf(Lower.Major, Lower.Minor + 1, 0);
		}
		else
		{
			if (Lower.Patch == MAX_int32)
			{
				return false;
			}
			Upper = MakeLowestOf(Lower.Major, Lower.Minor, Lower.Patch + 1);
		}

		OutSet.Add({ EOperator::GreaterOrEqual, MoveTemp(Lower) });
		OutSet.Add({ EOperator::Less, MoveTemp(Upper) });
		return true;
	}

	EOperator Operator = EOperator::Equal;
	FStringView VersionText = Text;
	for (const FPrefix& Prefix : Prefixes)
	{
		if (Text.StartsWith(Prefix.Text))
		{
			Operator = Prefix.Operator;
			VersionText = Text.RightChop(FCString::Strlen(Prefix.Text));
			break;
		}
	}

	FComparator Comparator;
	Comparator.Operator = Operator;
	if (!FSemver::Parse(VersionText, Comparator.Version))
	{
		return false;
	}
	OutSet.Add(MoveTemp(Comparator));
	return true;
}

bool FSemverRange::Matches(const FComparator& Comparator, const FSemver& Version)
{
	const int32 Result = Version.Compare(Comparator.Version);
	switch (Comparator.Operator)
	{
	case EOperator::Equal:
		return Result == 0;
	case EOperator::Greater:
		return Result > 0;
	case EOperator::GreaterOrEqual:
		return Result >= 0;
	case EOperator::Less:
		return Result < 0;
	case EOperator::LessOrEqual:
		return Result <= 0;
	}
	return false;
}

bool FSemverRange::IsSatisfiedBy(const FSemver& Version) const
{
	using namespace SemverPrivate;

	for (const TArray<FComparator>& Set : ComparatorSets)
	{
		bool bAllMatch = true;
		bool bPreReleaseAllowed = !Version.IsPreRelease();
		for (const FComparator& Comparator : Set)
		{
			if (!Matches(Comparator, Version))
			{
				bAllMatch = false;
				break;
			}
			if (Comparator.Version.IsPreRelease() && HasSameCore(Comparator.Version, Version))
			{
				bPreReleaseAllowed = true;
			}
		}
		if (bAllMatch && bPreReleaseAllowed)
		{
			return true;
		}
	}
	return false;
}

FStringView TrimVersionSpaces(FStringView Text)
{
	while (Text.StartsWith(TEXT(' ')))
	{
		Text.RightChopInline(1);
	}
	while (Text.EndsWith(TEXT(' ')))
	{
		Text.LeftChopInline(1);
	}
	return Text;
}

bool IsValidVersionOrRange(const FStringView Text)
{
	FSemverRange Range;
	return FSemverRange::Parse(TrimVersionSpaces(Text), Range);
}
} // namespace UE::ArtifactDownloadManager
