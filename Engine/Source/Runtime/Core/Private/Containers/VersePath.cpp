// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/VersePath.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Char.h"
#include "Misc/OutputDevice.h"
#include "UObject/PropertyPortFlags.h"

#define LOCTEXT_NAMESPACE "VersePath"

namespace UE::VersePath::Private
{
	static const FText IdentDefaultTerm = LOCTEXT("IdentDefaultTerm", "Verse identifier");

	// Read on every check rather than cached, so a change takes effect immediately.
	// Runtime entity naming reads it too, so servers and clients must use the same value or they can name the same entity differently.
	static bool bEnforceVerseIdentifierNames = true;
	static FAutoConsoleVariableRef CVarEnforceVerseIdentifierNames(
		TEXT("Verse.EnforceIdentifierNames"),
		bEnforceVerseIdentifierNames,
		TEXT("When true (default), names of entities and prefabs, and names chosen for assets by scripts and tools, must be legal ")
		TEXT("Verse identifiers, and generated entity names are made legal. When false, the previous, more permissive naming ")
		TEXT("behavior is restored. Must be set to the same value on servers and clients."),
		ECVF_Default);

	struct FNullTerminal
	{
		explicit FNullTerminal() = default;
	};

	FORCEINLINE bool operator==(const TCHAR* Ch, FNullTerminal) { return *Ch == TEXT('\0'); }
	FORCEINLINE bool operator!=(const TCHAR* Ch, FNullTerminal) { return *Ch != TEXT('\0'); }

	FORCEINLINE bool IsAlpha(TCHAR Ch)
	{
		return Ch == '_' || (Ch >= 'A' && Ch <= 'Z') || (Ch >= 'a' && Ch <= 'z');
	}

	FORCEINLINE bool IsNum(TCHAR Ch)
	{
		return (Ch >= '0' && Ch <= '9');
	}

	FORCEINLINE bool IsAlphaNum(TCHAR Ch)
	{
		return IsAlpha(Ch) || IsNum(Ch);
	};

	template <typename EndType>
	FStringView GetPathSection(const TCHAR* Start, EndType End)
	{
		const TCHAR* Ptr = Start;
		while ((Ptr != End) && (*Ptr != TEXT('/')))
		{
			++Ptr;
		}
		const int32 Len = int32(Ptr - Start);
		return FStringView(Start, Len);
	}

	FText MakeInvalidCharsMessage(const TSet<TCHAR>& InvalidChars, const FText& Owner)
	{
		if (InvalidChars.IsEmpty())
		{
			return FText::GetEmpty();
		}

		bool bContainsWhitespace = false;
		FString InvalidCharsNoWhitespace;
		InvalidCharsNoWhitespace.Reserve(InvalidChars.Num() * 2);
		for (TCHAR InvalidChar : InvalidChars)
		{
			if (FChar::IsWhitespace(InvalidChar))
			{
				bContainsWhitespace = true;
			}
			else
			{
				if (!InvalidCharsNoWhitespace.IsEmpty())
				{
					InvalidCharsNoWhitespace.AppendChar(TEXT(' '));
				}
				InvalidCharsNoWhitespace.AppendChar(InvalidChar);
			}
		}

		if (bContainsWhitespace && !InvalidCharsNoWhitespace.IsEmpty())
		{
			return FText::Format(
				LOCTEXT("ForbiddenWhitescapeAndChars", "{0} cannot contain whitespace characters or the following characters: {1}"),
				Owner,
				FText::AsCultureInvariant(MoveTemp(InvalidCharsNoWhitespace)));

		}
		else if (bContainsWhitespace)
		{
			return FText::Format(LOCTEXT("ForbiddenWhitescape", "{0} cannot contain whitespace characters"), Owner);
		}
		else
		{
			return FText::Format(
				LOCTEXT("ForbiddenChars", "{0} cannot contain the following characters: {1}"),
				Owner,
				FText::AsCultureInvariant(MoveTemp(InvalidCharsNoWhitespace)));
		}
	}

	template <typename EndType>
	bool ParseChar(TCHAR Ch, const TCHAR*& Ptr, EndType End)
	{
		const TCHAR* LocalPtr = Ptr;
		if (LocalPtr == End || *LocalPtr != Ch)
		{
			return false;
		}

		Ptr = LocalPtr + 1;
		return true;
	}

	FORCEINLINE bool IsValidDomainLabelChar(TCHAR Ch)
	{
		return Ch == TEXT('-') || Ch == TEXT('.') || IsAlphaNum(Ch);
	}

	template <typename EndType>
	TSet<TCHAR> GetDomainLabelInvalidChars(const TCHAR* Ptr, EndType End)
	{
		TSet<TCHAR> InvalidChars;
		while (Ptr != End)
		{
			TCHAR Ch = *Ptr;
			if (!IsValidDomainLabelChar(Ch))
			{
				InvalidChars.Add(Ch);
			}
			++Ptr;
		}
		return InvalidChars;
	}

	template <typename EndType>
	FText MakeDomainLabelInvalidCharsMessage(const TCHAR* Ptr, EndType End)
	{
		const TSet<TCHAR> InvalidChars = GetDomainLabelInvalidChars(Ptr, End);
		return MakeInvalidCharsMessage(InvalidChars, LOCTEXT("DomainLabel", "Domain label"));
	}

	template <typename EndType>
	bool ParseDomainLabel(const TCHAR*& Ptr, EndType End, FText* OutErrorMessage = nullptr)
	{
		const TCHAR* LocalPtr = Ptr;
		if (LocalPtr == End)
		{
			if (OutErrorMessage)
			{
				*OutErrorMessage = LOCTEXT("LabelEmpty", "Domain label cannot be empty");
			}
			return false;
		}

		if (!IsAlphaNum(*LocalPtr))
		{
			if (OutErrorMessage)
			{
				TCHAR Ch = *LocalPtr;
				if (Ch == TEXT('-'))
				{
					*OutErrorMessage = LOCTEXT("LabelStartWithDash", "Domain label cannot start with a dash");
				}
				else if (Ch == TEXT('.'))
				{
					*OutErrorMessage = LOCTEXT("LabelStartWithDot", "Domain label cannot start with a dot");
				}
				else
				{
					*OutErrorMessage = MakeDomainLabelInvalidCharsMessage(LocalPtr, End);
				}
			}
			return false;
		}

		++LocalPtr;
		for (;;)
		{
			if (LocalPtr == End)
			{
				break;
			}

			TCHAR Ch = *LocalPtr;
			if (IsValidDomainLabelChar(Ch))
			{
				++LocalPtr;
			}
			else
			{
				if (OutErrorMessage)
				{
					*OutErrorMessage = MakeDomainLabelInvalidCharsMessage(LocalPtr, End);
				}
				return false;
			}
		}

		Ptr = LocalPtr;
		return true;
	}

	template <typename EndType>
	TSet<TCHAR> GetIdentInvalidChars(const TCHAR* Ptr, EndType End)
	{
		TSet<TCHAR> InvalidChars;
		while (Ptr != End)
		{
			TCHAR Ch = *Ptr;
			if (!IsAlphaNum(Ch))
			{
				InvalidChars.Add(Ch);
			}
			++Ptr;
		}
		return InvalidChars;
	}

	template <typename EndType>
	FText MakeIdentInvalidCharsMessage(const TCHAR* Ptr, EndType End, const FText& IdentTerm)
	{
		const TSet<TCHAR> InvalidChars = GetIdentInvalidChars(Ptr, End);
		return MakeInvalidCharsMessage(InvalidChars, IdentTerm);
	}

	template <typename EndType>
	bool ParseIdent(const TCHAR*& Ptr, EndType End, FText* OutErrorMessage = nullptr, const FText* IdentTermReplacement = nullptr)
	{
		const FText& IdentTermToUse = IdentTermReplacement ? *IdentTermReplacement : IdentDefaultTerm;

		auto EndReached =
			[End](const TCHAR* Ptr)
			{
				return Ptr == End;
			};

		const TCHAR* LocalPtr = Ptr;
		if (EndReached(LocalPtr))
		{
			if (OutErrorMessage)
			{
				*OutErrorMessage = FText::Format(LOCTEXT("IdentEmpty", "{0} cannot be empty"), IdentTermToUse);
			}
			return false;
		}

		if (!IsAlpha(*LocalPtr))
		{
			if (OutErrorMessage)
			{
				if (IsNum(*LocalPtr))
				{
					*OutErrorMessage = FText::Format(LOCTEXT("IdentStartWithNumber", "{0} cannot start with a number"), IdentTermToUse);
				}
				else
				{
					*OutErrorMessage = MakeIdentInvalidCharsMessage(LocalPtr, End, IdentTermToUse);
				}
			}
			return false;
		}

		++LocalPtr;
		for (;;)
		{
			if (EndReached(LocalPtr))
			{
				break;
			}

			if (IsAlphaNum(*LocalPtr))
			{
				++LocalPtr;
			}
			else
			{
				if (OutErrorMessage)
				{
					*OutErrorMessage = MakeIdentInvalidCharsMessage(LocalPtr, End, IdentTermToUse);
				}
				return false;
			}
		}

		Ptr = LocalPtr;
		return true;
	}

	FORCEINLINE void MakeInvalidDomainErrorMessage(const FStringView Domain, FText& OutErrorMessage)
	{
		OutErrorMessage = FText::Format(LOCTEXT("InvalidDomain", "Invalid Verse domain \"{0}\" : {1}"), FText::FromStringView(Domain), OutErrorMessage);
	}

	template <typename EndType>
	bool ParseDomain(const TCHAR*& Ptr, EndType End, FText* OutErrorMessage = nullptr)
	{
		const TCHAR* DomainStart = Ptr;

		// Determine end of the first label (up to '@' or End)
		const TCHAR* FirstLabelEnd = Ptr;
		while (FirstLabelEnd != End && *FirstLabelEnd != TEXT('@'))
		{
			++FirstLabelEnd;
		}

		if (!ParseDomainLabel(Ptr, FirstLabelEnd, OutErrorMessage))
		{
			if (OutErrorMessage)
			{
				const FStringView Domain = GetPathSection(DomainStart, End);
				if (!Domain.IsEmpty())
				{
					MakeInvalidDomainErrorMessage(Domain, *OutErrorMessage);
				}
				else
				{
					*OutErrorMessage = LOCTEXT("EmptyDomain", "Verse domain cannot be empty");
				}
			}
			return false;
		}

		// If there is an '@', consume it and parse the rest as a full label to End
		if (ParseChar('@', Ptr, End))
		{
			if (!ParseDomainLabel(Ptr, End, OutErrorMessage))
			{
				if (OutErrorMessage)
				{
					const FStringView Domain = GetPathSection(DomainStart, End);
					if (ensure(!Domain.IsEmpty()))
					{
						MakeInvalidDomainErrorMessage(Domain, *OutErrorMessage);
					}
				}
				return false;
			}
		}

		return true;
	}

	template <typename EndType>
	bool ParseSubpath(const TCHAR*& Ptr, EndType End, FText* OutErrorMessage = nullptr)
	{
		for (;;)
		{
			const TCHAR* IdentStart = Ptr;
			const FStringView PathSection = GetPathSection(IdentStart, End);
			if (!ParseIdent(Ptr, IdentStart + PathSection.Len(), OutErrorMessage))
			{
				if (OutErrorMessage)
				{
					if (!PathSection.IsEmpty())
					{
						*OutErrorMessage = FText::Format(LOCTEXT("InvalidIdentifierInSubPath", "Invalid subpath \"{0}\" : {1}"), FText::FromStringView(PathSection), *OutErrorMessage);
					}
					else if (IdentStart == End)
					{
						*OutErrorMessage = LOCTEXT("EndWithSlash", "Verse path cannot end with a slash");
					}
					else
					{
						*OutErrorMessage = LOCTEXT("ConsecutiveSlashes", "Verse path cannot have consecutive slashes");
					}
				}
				return false;
			}

			if (!ParseChar('/', Ptr, End))
			{
				return true;
			}
		}
	}

	template <typename EndType>
	bool ParsePath(const TCHAR*& Ptr, EndType End, FText* OutErrorMessage = nullptr)
	{
		if (!ParseChar('/', Ptr, End))
		{
			if (OutErrorMessage)
			{
				*OutErrorMessage = LOCTEXT("StartWithSlash", "Verse path must start with a slash");
			}
			return false;
		}

		const FStringView Domain = GetPathSection(Ptr, End);
		if (!ParseDomain(Ptr, Ptr + Domain.Len(), OutErrorMessage))
		{
			return false;
		}

		if (ParseChar('/', Ptr, End))
		{
			if (!ParseSubpath(Ptr, End, OutErrorMessage))
			{
				return false;
			}
		}

		return true;
	}

	template <typename EndType>
	bool IsValidVersePath(const TCHAR* Ptr, EndType End, FText* OutErrorMessage = nullptr)
	{
		const bool bResult = UE::VersePath::Private::ParsePath(Ptr, End, OutErrorMessage);
		// Make sure the entire string was parsed.
		return bResult && Ptr == End;
	}

	template <typename EndType>
	bool IsValidDomain(const TCHAR* Ptr, EndType End, FText* OutErrorMessage = nullptr)
	{
		const bool bResult = UE::VersePath::Private::ParseDomain(Ptr, End, OutErrorMessage);
		// Make sure the entire string was parsed.
		return bResult && Ptr == End;
	}

	template <typename EndType>
	bool IsValidSubpath(const TCHAR* Ptr, EndType End, FText* OutErrorMessage = nullptr)
	{
		const bool bResult = UE::VersePath::Private::ParseSubpath(Ptr, End, OutErrorMessage);
		// Make sure the entire string was parsed.
		return bResult && Ptr == End;
	}

	template <typename EndType>
	bool IsValidIdent(const TCHAR* Ptr, EndType End, FText* OutErrorMessage = nullptr, const FText* IdentTermReplacement = nullptr)
	{
		const bool bResult = UE::VersePath::Private::ParseIdent(Ptr, End, OutErrorMessage, IdentTermReplacement);
		// Make sure the entire string was parsed.
		return bResult && Ptr == End;
	}

	// The length of the leading slash and Verse domain of Path: everything up to the second slash, if there is one
	FORCEINLINE int32 GetDomainEnd(FStringView Path)
	{
		int32 Index = 1;
		while (Index < Path.Len() && Path[Index] != TEXT('/'))
		{
			++Index;
		}
		return FMath::Min(Index, Path.Len());
	}

	// Compares the first Count characters of two Verse path strings case-sensitively, except for their Verse domains,
	// which compare as if lowercase. Both strings must hold at least Count characters.
	int32 CompareFoldingDomainCase(FStringView Lhs, FStringView Rhs, int32 Count)
	{
		const int32 LhsDomainEnd = GetDomainEnd(Lhs);
		const int32 RhsDomainEnd = GetDomainEnd(Rhs);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const TCHAR LhsCh = Index < LhsDomainEnd ? FChar::ToLower(Lhs[Index]) : Lhs[Index];
			const TCHAR RhsCh = Index < RhsDomainEnd ? FChar::ToLower(Rhs[Index]) : Rhs[Index];
			if (LhsCh != RhsCh)
			{
				return int32(LhsCh) - int32(RhsCh);
			}
		}
		return 0;
	}
}

FString UE::Core::FVersePath::GetVerseDomain() const
{
	return FString(GetVerseDomainAsStringView());
}

FStringView UE::Core::FVersePath::GetVerseDomainAsStringView() const
{
	// The Verse domain is everything between the leading slash and the next one. FPathViews::GetMountPointNameFromPath
	// is not used for it: it strips a "Classes_" prefix, which a Verse domain can start with.
	FStringView PathAfterRoot = PathString;
	if (!PathAfterRoot.StartsWith(TEXT('/')))
	{
		return FStringView();
	}

	PathAfterRoot.RightChopInline(1);
	int32 DomainEnd = INDEX_NONE;
	return PathAfterRoot.FindChar(TEXT('/'), DomainEnd) ? PathAfterRoot.Left(DomainEnd) : PathAfterRoot;
}

int32 UE::Core::FVersePath::Compare(const FVersePath& Other) const
{
	const int32 Len = PathString.Len();
	const int32 OtherLen = Other.PathString.Len();
	const int32 Result = UE::VersePath::Private::CompareFoldingDomainCase(PathString, Other.PathString, FMath::Min(Len, OtherLen));
	return Result != 0 ? Result : Len - OtherLen;
}

bool UE::Core::FVersePath::IsBaseOf(const FVersePath& Other, FStringView* OutLeafPath) const
{
	if (!PathString.IsEmpty()
		&& Other.PathString.Len() >= PathString.Len()
		&& UE::VersePath::Private::CompareFoldingDomainCase(PathString, Other.PathString, PathString.Len()) == 0)
	{
		if (PathString.Len() == Other.PathString.Len() || Other.PathString[PathString.Len()] == TEXT('/'))
		{
			if (OutLeafPath != nullptr)
			{
				*OutLeafPath = FStringView(Other.PathString).RightChop(PathString.Len() + 1);
			}
			return true;
		}
	}

	if (OutLeafPath != nullptr)
	{
		OutLeafPath->Reset();
	}
	return false;
}

bool UE::Core::FVersePath::IsValidFullPath(const TCHAR* String, FText* OutErrorMessage)
{
	return UE::VersePath::Private::IsValidVersePath(String, UE::VersePath::Private::FNullTerminal{}, OutErrorMessage);
}

bool UE::Core::FVersePath::IsValidFullPath(const TCHAR* String, int32 Len, FText* OutErrorMessage)
{
	return UE::VersePath::Private::IsValidVersePath(String, String + Len, OutErrorMessage);
}

bool UE::Core::FVersePath::IsValidDomain(const TCHAR* String, FText* OutErrorMessage)
{
	return UE::VersePath::Private::IsValidDomain(String, UE::VersePath::Private::FNullTerminal{}, OutErrorMessage);
}

bool UE::Core::FVersePath::IsValidDomain(const TCHAR* String, int32 Len, FText* OutErrorMessage)
{
	return UE::VersePath::Private::IsValidDomain(String, String + Len, OutErrorMessage);
}

bool UE::Core::FVersePath::IsValidSubpath(const TCHAR* String, FText* OutErrorMessage)
{
	return UE::VersePath::Private::IsValidSubpath(String, UE::VersePath::Private::FNullTerminal{}, OutErrorMessage);
}

bool UE::Core::FVersePath::IsValidSubpath(const TCHAR* String, int32 Len, FText* OutErrorMessage)
{
	return UE::VersePath::Private::IsValidSubpath(String, String + Len, OutErrorMessage);
}

bool UE::Core::FVersePath::IsValidIdent(const TCHAR* String, FText* OutErrorMessage, const FText* IdentTermReplacement)
{
	return UE::Core::IsValidVerseIdentifier(FStringView(String), OutErrorMessage, IdentTermReplacement);
}

bool UE::Core::FVersePath::IsValidIdent(const TCHAR* String, int32 Len, FText* OutErrorMessage, const FText* IdentTermReplacement)
{
	return UE::Core::IsValidVerseIdentifier(FStringView(String, Len), OutErrorMessage, IdentTermReplacement);
}

bool UE::Core::ShouldEnforceVerseIdentifierNames()
{
	return UE::VersePath::Private::bEnforceVerseIdentifierNames;
}

bool UE::Core::IsValidVerseIdentifier(FStringView Ident, FText* OutErrorMessage, const FText* IdentTermReplacement)
{
	if (OutErrorMessage)
	{
		*OutErrorMessage = FText::GetEmpty();
	}

	const TCHAR* Begin = Ident.GetData();
	if (!UE::VersePath::Private::IsValidIdent(Begin, Begin + Ident.Len(), OutErrorMessage, IdentTermReplacement))
	{
		return false;
	}

	// The parser accepts "_" because it is a valid identifier start, but the lone underscore is reserved in Verse.
	if (Ident.Equals(TEXTVIEW("_")))
	{
		if (OutErrorMessage)
		{
			const FText& IdentTermToUse = IdentTermReplacement ? *IdentTermReplacement : UE::VersePath::Private::IdentDefaultTerm;
			*OutErrorMessage = FText::Format(LOCTEXT("IdentLoneUnderscore", "{0} cannot be a lone underscore; \"_\" is reserved"), IdentTermToUse);
		}
		return false;
	}

	return true;
}

bool UE::Core::FVersePath::TryMake(FVersePath& OutPath, const TCHAR* Path, FText* OutErrorMessage)
{
	return TryMake(OutPath, FStringView(Path), OutErrorMessage);
}

bool UE::Core::FVersePath::TryMake(FVersePath& OutPath, FStringView Path, FText* OutErrorMessage)
{
	if (!IsValidFullPath(Path.GetData(), Path.Len(), OutErrorMessage))
	{
		return false;
	}

	OutPath.PathString = FString(Path);
	return true;
}

bool UE::Core::FVersePath::TryMake(FVersePath& OutPath, const FString& Path, FText* OutErrorMessage)
{
	return TryMake(OutPath, FStringView(Path), OutErrorMessage);
}

bool UE::Core::FVersePath::TryMake(FVersePath& OutPath, FString&& Path, FText* OutErrorMessage)
{
	if (!IsValidFullPath(*Path, Path.Len(), OutErrorMessage))
	{
		return false;
	}

	OutPath.PathString = MoveTemp(Path);
	return true;
}

FString UE::Core::FVersePath::MakeKeyString(FStringView Path)
{
	FString Result(Path);
	if (!Result.IsEmpty() && Result[0] == TEXT('/'))
	{
		const int32 DomainEnd = UE::VersePath::Private::GetDomainEnd(Result);
		for (int32 Index = 1; Index < DomainEnd; ++Index)
		{
			Result[Index] = FChar::ToLower(Result[Index]);
		}
	}
	return Result;
}

uint32 UE::Core::GetTypeHash(const FVersePath& VersePath)
{
	// Hashes the Verse domain lowercased so that Verse paths that compare equal hash equally. StrCrc32 chains, so
	// lowercasing the domain in stack chunks of any count hashes like one StrCrc32 over the whole lowercased path.
	const FString& PathString = VersePath.ToString();
	const int32 DomainEnd = UE::VersePath::Private::GetDomainEnd(PathString);
	constexpr int32 ChunkLen = 64;
	TCHAR Chunk[ChunkLen + 1];
	uint32 Crc = 0;
	for (int32 ChunkStart = 0; ChunkStart < DomainEnd; ChunkStart += ChunkLen)
	{
		const int32 Count = FMath::Min(ChunkLen, DomainEnd - ChunkStart);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Chunk[Index] = FChar::ToLower(PathString[ChunkStart + Index]);
		}
		Chunk[Count] = TEXT('\0');
		Crc = FCrc::StrCrc32<TCHAR>(Chunk, Crc);
	}
	return FCrc::StrCrc32<TCHAR>(*PathString + DomainEnd, Crc);
}

bool UE::Core::FVersePath::ExportTextItem(FString& ValueStr, const FVersePath& DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const
{
	// A Verse path has no whitespace, commas, parentheses or quotes, so it needs no quoting to be delimited. An empty
	// one is quoted where it must be delimited, such as in an array, because writing nothing would turn an array
	// holding only an empty path into "()", an empty array.
	if (PathString.IsEmpty() && (PortFlags & PPF_Delimited))
	{
		ValueStr += TEXT("\"\"");
	}
	else
	{
		ValueStr += PathString;
	}
	return true;
}

bool UE::Core::FVersePath::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
{
	const TCHAR* Ptr = Buffer;
	FStringView Token;
	if (*Ptr == TEXT('"'))
	{
		const TCHAR* Start = ++Ptr;
		while (*Ptr && *Ptr != TEXT('"'))
		{
			++Ptr;
		}
		Token = FStringView(Start, int32(Ptr - Start));
		if (*Ptr != TEXT('"'))
		{
			if (ErrorText)
			{
				ErrorText->Logf(ELogVerbosity::Warning, TEXT("Missing closing quote in Verse path '%.*s'"), Token.Len(), Token.GetData());
			}
			return false;
		}
		++Ptr;
	}
	else
	{
		const TCHAR* Start = Ptr;
		while (*Ptr && !FChar::IsWhitespace(*Ptr) && *Ptr != TEXT(',') && *Ptr != TEXT(')'))
		{
			++Ptr;
		}
		Token = FStringView(Start, int32(Ptr - Start));
	}

	if (Token.IsEmpty())
	{
		PathString.Reset();
		Buffer = Ptr;
		return true;
	}

	FText ErrorMessage;
	if (!TryMake(*this, Token, &ErrorMessage))
	{
		if (ErrorText)
		{
			ErrorText->Logf(ELogVerbosity::Warning, TEXT("Invalid Verse path '%.*s': %s"), Token.Len(), Token.GetData(), *ErrorMessage.ToString());
		}
		return false;
	}
	Buffer = Ptr;
	return true;
}

FString UE::Core::MakeValidVerseIdentifier(FStringView Str, const TCHAR* Fallback)
{
	checkSlow(IsValidVerseIdentifier(Fallback));

	FString Ident;
	Ident.Reserve(Str.Len() + 1);

	bool bIsLastCharWhitespace = false;
	for (TCHAR Char : Str)
	{
		if (UE::VersePath::Private::IsAlphaNum(Char))
		{
			if (Ident.IsEmpty() && UE::VersePath::Private::IsNum(Char))
			{
				Ident.AppendChar(TEXT('_'));
			}
			Ident.AppendChar(Char);
			bIsLastCharWhitespace = false;
		}
		else if (FChar::IsWhitespace(Char) && !Ident.IsEmpty() && Ident[Ident.Len() - 1] != TEXT('_'))
		{
			Ident.AppendChar(TEXT('_'));
			bIsLastCharWhitespace = true;
		}
	}

	if (bIsLastCharWhitespace && Ident.Len() > 1)
	{
		Ident.RemoveFromEnd(TEXT("_"));
	}

	// Nothing legal remained, or only the reserved lone underscore.
	if (Ident.IsEmpty() || Ident.Equals(TEXT("_")))
	{
		return FString(Fallback);
	}

	return Ident;
}

#undef LOCTEXT_NAMESPACE
