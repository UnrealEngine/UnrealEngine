// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/VerseFontFamily.h"

#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Misc/Char.h"

namespace UE::VerseAssets::Fonts
{
namespace Private
{
	enum class ETokenKind : uint8 { Weight, Style, Width };

	struct FNameToken
	{
		const TCHAR* Text;
		ETokenKind Kind;
		float Value;
	};

	// Lowercase and without separators, so "Semi Bold", "Semi-Bold" and "SemiBold" all match "semibold".
	// No "roman": it names the upright style and appears in family names such as "Times New Roman".
	constexpr FNameToken NameTokens[] =
	{
		{ TEXT("thin"),           ETokenKind::Weight, 100.f },
		{ TEXT("hairline"),       ETokenKind::Weight, 100.f },
		{ TEXT("extralight"),     ETokenKind::Weight, 200.f },
		{ TEXT("ultralight"),     ETokenKind::Weight, 200.f },
		{ TEXT("light"),          ETokenKind::Weight, 300.f },
		{ TEXT("semilight"),      ETokenKind::Weight, 350.f },
		{ TEXT("demilight"),      ETokenKind::Weight, 350.f },
		{ TEXT("regular"),        ETokenKind::Weight, 400.f },
		{ TEXT("normal"),         ETokenKind::Weight, 400.f },
		{ TEXT("book"),           ETokenKind::Weight, 400.f },
		{ TEXT("medium"),         ETokenKind::Weight, 500.f },
		{ TEXT("semibold"),       ETokenKind::Weight, 600.f },
		{ TEXT("demibold"),       ETokenKind::Weight, 600.f },
		{ TEXT("bold"),           ETokenKind::Weight, 700.f },
		{ TEXT("extrabold"),      ETokenKind::Weight, 800.f },
		{ TEXT("ultrabold"),      ETokenKind::Weight, 800.f },
		{ TEXT("black"),          ETokenKind::Weight, 900.f },
		{ TEXT("heavy"),          ETokenKind::Weight, 900.f },
		{ TEXT("extrablack"),     ETokenKind::Weight, 950.f },
		{ TEXT("ultrablack"),     ETokenKind::Weight, 950.f },
		{ TEXT("italic"),         ETokenKind::Style,  1.f },
		{ TEXT("oblique"),        ETokenKind::Style,  1.f },
		{ TEXT("ultracondensed"), ETokenKind::Width,  0.5f },
		{ TEXT("extracondensed"), ETokenKind::Width,  0.625f },
		{ TEXT("condensed"),      ETokenKind::Width,  0.75f },
		{ TEXT("narrow"),         ETokenKind::Width,  0.75f },
		{ TEXT("semicondensed"),  ETokenKind::Width,  0.875f },
		{ TEXT("semiexpanded"),   ETokenKind::Width,  1.125f },
		{ TEXT("expanded"),       ETokenKind::Width,  1.25f },
		{ TEXT("extraexpanded"),  ETokenKind::Width,  1.5f },
		{ TEXT("ultraexpanded"),  ETokenKind::Width,  2.f },
	};

	const FNameToken* FindNameToken(FStringView Text)
	{
		for (const FNameToken& Token : NameTokens)
		{
			if (Text.Equals(Token.Text, ESearchCase::CaseSensitive))
			{
				return &Token;
			}
		}
		return nullptr;
	}

	/**
	 * Splits Text into tokens that cover all of it, preferring longer tokens first,
	 * so a lowercase run such as "bolditalic" reads as "bold" and "italic".
	 */
	bool SplitIntoTokens(FStringView Text, TArray<const FNameToken*, TInlineAllocator<4>>& OutTokens)
	{
		if (Text.IsEmpty())
		{
			return true;
		}
		for (int32 Length = Text.Len(); Length > 0; --Length)
		{
			const FNameToken* Token = FindNameToken(Text.Left(Length));
			if (!Token)
			{
				continue;
			}
			OutTokens.Add(Token);
			if (SplitIntoTokens(Text.RightChop(Length), OutTokens))
			{
				return true;
			}
			OutTokens.Pop(EAllowShrinking::No);
		}
		return false;
	}

	/**
	 * Splits on spaces, '-', '_' and other punctuation, on lower-to-upper case changes and on letter/digit changes.
	 * Lowercases each word.
	 */
	TArray<FString> SplitNameWords(FStringView Name)
	{
		TArray<FString> Words;
		FString Current;
		auto Flush = [&Words, &Current]()
		{
			if (!Current.IsEmpty())
			{
				Words.Add(MoveTemp(Current));
				Current.Reset();
			}
		};

		TCHAR Previous = 0;
		for (const TCHAR Char : Name)
		{
			if (!FChar::IsAlnum(Char))
			{
				Flush();
				Previous = 0;
				continue;
			}
			const bool bCaseBoundary = FChar::IsUpper(Char) && FChar::IsLower(Previous);
			const bool bDigitBoundary = Previous != 0 && FChar::IsDigit(Char) != FChar::IsDigit(Previous);
			if (bCaseBoundary || bDigitBoundary)
			{
				Flush();
			}
			Current.AppendChar(FChar::ToLower(Char));
			Previous = Char;
		}
		Flush();
		return Words;
	}
} // namespace Private

void ApplyNameTokens(FStringView Name, TOptional<float>& OutWeight, TOptional<EVerseFontStyle>& OutStyle,
	TOptional<float>& OutWidth)
{
	using namespace Private;

	// The face's own words follow the family name, so only the trailing run of words that are all tokens describes the
	// face: "Black Ops One" has none, "Black Ops One Bold" has "Bold". Within the run the last token of each kind wins;
	// an attribute set before the name is read still wins over the name.
	using FWordTokens = TArray<const FNameToken*, TInlineAllocator<4>>;
	TArray<FWordTokens> Run;
	const TArray<FString> Words = SplitNameWords(Name);
	for (int32 Index = 0; Index < Words.Num(); ++Index)
	{
		// Prefer the two-word merge so "Extra Bold" reads as one token rather than "extra" (not a token) and "bold".
		FWordTokens Tokens;
		if (Index + 1 < Words.Num() && SplitIntoTokens(Words[Index] + Words[Index + 1], Tokens))
		{
			++Index;
		}
		else if (!SplitIntoTokens(Words[Index], Tokens))
		{
			Run.Reset();
			continue;
		}
		Run.Add(MoveTemp(Tokens));
	}

	TOptional<float> NameWeight;
	TOptional<EVerseFontStyle> NameStyle;
	TOptional<float> NameWidth;
	for (const FWordTokens& Tokens : Run)
	{
		for (const FNameToken* Token : Tokens)
		{
			switch (Token->Kind)
			{
			case ETokenKind::Weight:
				NameWeight = Token->Value;
				break;
			case ETokenKind::Style:
				NameStyle = EVerseFontStyle::Italic;
				break;
			case ETokenKind::Width:
				NameWidth = Token->Value;
				break;
			}
		}
	}

	if (!OutWeight.IsSet())
	{
		OutWeight = NameWeight;
	}
	if (!OutStyle.IsSet())
	{
		OutStyle = NameStyle;
	}
	if (!OutWidth.IsSet())
	{
		OutWidth = NameWidth;
	}
}

} // namespace UE::VerseAssets::Fonts
