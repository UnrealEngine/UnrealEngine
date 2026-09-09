// Copyright Epic Games, Inc. All Rights Reserved.

#include "CapabilityMarkdownParser.h"

#include "Containers/Array.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Char.h"

namespace UE::AgentPluginToolset::Private
{
	constexpr TCHAR FrontmatterDelimiter[] = TEXT("---");
	constexpr TCHAR FrontmatterTerminator[] = TEXT("...");

	/// Number of leading space or tab characters. A blank line reports the whole line length.
	int32 GetIndentation(const FString& Line)
	{
		int32 Indentation = 0;
		while (Indentation < Line.Len() && (Line[Indentation] == TEXT(' ') || Line[Indentation] == TEXT('\t')))
		{
			++Indentation;
		}
		return Indentation;
	}

	bool IsBlank(const FString& Line)
	{
		return Line.TrimStartAndEnd().IsEmpty();
	}

	/// Removes the smallest indentation shared by every non-blank line. Blank lines become empty.
	void Dedent(TArray<FString>& InOutLines)
	{
		int32 CommonIndentation = MAX_int32;
		for (const FString& Line : InOutLines)
		{
			if (!IsBlank(Line))
			{
				CommonIndentation = FMath::Min(CommonIndentation, GetIndentation(Line));
			}
		}
		if (CommonIndentation == MAX_int32)
		{
			CommonIndentation = 0;
		}
		for (FString& Line : InOutLines)
		{
			Line = IsBlank(Line) ? FString() : Line.RightChop(CommonIndentation);
		}
	}

	bool TryUnescapeDoubleQuoted(const FString& Value, FString& OutValue)
	{
		OutValue.Reset();
		OutValue.Reserve(Value.Len());
		for (int32 Index = 0; Index < Value.Len(); ++Index)
		{
			const TCHAR Character = Value[Index];
			if (Character == TEXT('\\'))
			{
				if (Index + 1 >= Value.Len())
				{
					return false;
				}
				const TCHAR Escaped = Value[Index + 1];
				if (Escaped == TEXT('n'))
				{
					OutValue.AppendChar(TEXT('\n'));
					++Index;
					continue;
				}
				if (Escaped == TEXT('t'))
				{
					OutValue.AppendChar(TEXT('\t'));
					++Index;
					continue;
				}
				if (Escaped == TEXT('"') || Escaped == TEXT('\\') || Escaped == TEXT('/'))
				{
					OutValue.AppendChar(Escaped);
					++Index;
					continue;
				}
				return false;
			}
			if (Character == TEXT('"'))
			{
				return false;
			}
			OutValue.AppendChar(Character);
		}
		return true;
	}

	bool TryUnquote(const FString& Value, FString& OutValue)
	{
		if (Value.StartsWith(TEXT("\""), ESearchCase::CaseSensitive))
		{
			return Value.Len() >= 2 && Value.EndsWith(TEXT("\""), ESearchCase::CaseSensitive) && TryUnescapeDoubleQuoted(Value.Mid(1, Value.Len() - 2), OutValue);
		}
		if (Value.StartsWith(TEXT("'"), ESearchCase::CaseSensitive))
		{
			if (Value.Len() < 2 || !Value.EndsWith(TEXT("'"), ESearchCase::CaseSensitive))
			{
				return false;
			}
			const FString UnquotedValue = Value.Mid(1, Value.Len() - 2);
			OutValue.Reset();
			OutValue.Reserve(UnquotedValue.Len());
			for (int32 Index = 0; Index < UnquotedValue.Len(); ++Index)
			{
				if (UnquotedValue[Index] != TEXT('\''))
				{
					OutValue.AppendChar(UnquotedValue[Index]);
					continue;
				}
				if (Index + 1 >= UnquotedValue.Len() || UnquotedValue[Index + 1] != TEXT('\''))
				{
					return false;
				}
				OutValue.AppendChar(TEXT('\''));
				++Index;
			}
			return true;
		}
		OutValue = Value;
		return true;
	}

	/// Joins lines the way YAML folds a '>' block while preserving breaks around more-indented lines.
	FString Fold(const TArray<FString>& Lines)
	{
		FString Result;
		for (int32 Index = 0; Index < Lines.Num(); ++Index)
		{
			const FString& Line = Lines[Index];
			if (Line.IsEmpty())
			{
				if (Index > 0 && !Lines[Index - 1].IsEmpty() && FChar::IsWhitespace(Lines[Index - 1][0]))
				{
					Result.Append(TEXT("\n"));
				}
				Result.Append(TEXT("\n"));
				continue;
			}
			if (Index > 0 && !Lines[Index - 1].IsEmpty())
			{
				const bool bCurrentLineIsMoreIndented = FChar::IsWhitespace(Line[0]);
				const bool bPreviousLineIsMoreIndented = FChar::IsWhitespace(Lines[Index - 1][0]);
				Result.AppendChar(bCurrentLineIsMoreIndented || bPreviousLineIsMoreIndented ? TEXT('\n') : TEXT(' '));
			}
			Result.Append(Line);
		}
		return Result;
	}

	enum class EBlockChomping
	{
		Clip,
		Strip,
		Keep,
	};

	int32 FindYamlComment(const FString& Value, int32 SearchStart = 0)
	{
		for (int32 Index = SearchStart; Index < Value.Len(); ++Index)
		{
			if (Value[Index] == TEXT('#') && (Index == 0 || FChar::IsWhitespace(Value[Index - 1])))
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	EBlockChomping GetBlockChomping(const FString& BlockHeader)
	{
		FString Header = BlockHeader;
		const int32 CommentIndex = FindYamlComment(Header, 1);
		if (CommentIndex != INDEX_NONE)
		{
			Header.LeftInline(CommentIndex);
		}
		for (int32 Index = 1; Index < Header.Len() && !FChar::IsWhitespace(Header[Index]); ++Index)
		{
			if (Header[Index] == TEXT('-'))
			{
				return EBlockChomping::Strip;
			}
			if (Header[Index] == TEXT('+'))
			{
				return EBlockChomping::Keep;
			}
		}
		return EBlockChomping::Clip;
	}

	bool IsValidBlockHeader(const FString& BlockHeader)
	{
		FString Header = BlockHeader;
		const int32 CommentIndex = FindYamlComment(Header, 1);
		if (CommentIndex != INDEX_NONE)
		{
			Header.LeftInline(CommentIndex);
		}
		Header.TrimEndInline();
		if (Header.IsEmpty() || (Header[0] != TEXT('|') && Header[0] != TEXT('>')))
		{
			return true;
		}

		bool bHasChompingIndicator = false;
		for (int32 Index = 1; Index < Header.Len(); ++Index)
		{
			const TCHAR Character = Header[Index];
			if ((Character == TEXT('+') || Character == TEXT('-')) && !bHasChompingIndicator)
			{
				bHasChompingIndicator = true;
				continue;
			}
			return false;
		}
		return true;
	}

	FString StripPlainScalarComment(const FString& InlineValue)
	{
		int32 SearchStart = 0;
		if (InlineValue.StartsWith(TEXT("'"), ESearchCase::CaseSensitive) || InlineValue.StartsWith(TEXT("\""), ESearchCase::CaseSensitive))
		{
			const TCHAR Quote = InlineValue[0];
			bool bFoundClosingQuote = false;
			for (int32 Index = 1; Index < InlineValue.Len(); ++Index)
			{
				if (Quote == TEXT('"') && InlineValue[Index] == TEXT('\\') && Index + 1 < InlineValue.Len())
				{
					++Index;
					continue;
				}
				if (Quote == TEXT('\'') && InlineValue[Index] == TEXT('\'') && Index + 1 < InlineValue.Len() && InlineValue[Index + 1] == TEXT('\''))
				{
					++Index;
					continue;
				}
				if (InlineValue[Index] == Quote)
				{
					SearchStart = Index + 1;
					bFoundClosingQuote = true;
					break;
				}
			}
			if (!bFoundClosingQuote)
			{
				return InlineValue;
			}
		}
		const int32 CommentIndex = FindYamlComment(InlineValue, SearchStart);
		if (CommentIndex != INDEX_NONE)
		{
			return InlineValue.Left(CommentIndex).TrimEnd();
		}
		return InlineValue;
	}

	bool TryBuildScalar(const FString& InlineValue, TArray<FString>& InOutContinuationLines, FString& OutValue)
	{
		const bool bLiteralBlock = InlineValue.StartsWith(TEXT("|"), ESearchCase::CaseSensitive);
		const bool bFoldedBlock = InlineValue.StartsWith(TEXT(">"), ESearchCase::CaseSensitive);
		const FString TrimmedInlineValue = InlineValue.TrimStart();
		if (TrimmedInlineValue.StartsWith(TEXT("[")) || TrimmedInlineValue.StartsWith(TEXT("{")) || TrimmedInlineValue.StartsWith(TEXT("&")) || TrimmedInlineValue.StartsWith(TEXT("*")) || TrimmedInlineValue.StartsWith(TEXT("!")))
		{
			return false;
		}
		if (!bLiteralBlock && !bFoldedBlock)
		{
			for (const FString& ContinuationLine : InOutContinuationLines)
			{
				const FString TrimmedContinuationLine = ContinuationLine.TrimStart();
				if (TrimmedContinuationLine == TEXT("-") || TrimmedContinuationLine == TEXT("?") || TrimmedContinuationLine.StartsWith(TEXT("- ")) || TrimmedContinuationLine.StartsWith(TEXT("? ")) || TrimmedContinuationLine.StartsWith(TEXT("[")) || TrimmedContinuationLine.StartsWith(TEXT("{")) || TrimmedContinuationLine.StartsWith(TEXT("&")) || TrimmedContinuationLine.StartsWith(TEXT("*")) || TrimmedContinuationLine.StartsWith(TEXT("!")) || (InlineValue.IsEmpty() && TrimmedContinuationLine.Contains(TEXT(":"))))
				{
					return false;
				}
			}
		}
		if (bLiteralBlock || bFoldedBlock)
		{
			const EBlockChomping Chomping = GetBlockChomping(InlineValue);
			int32 TrailingEmptyLineCount = 0;
			while (!InOutContinuationLines.IsEmpty() && InOutContinuationLines.Last().IsEmpty())
			{
				InOutContinuationLines.Pop();
				++TrailingEmptyLineCount;
			}
			Dedent(InOutContinuationLines);
			OutValue = bLiteralBlock ? FString::Join(InOutContinuationLines, TEXT("\n")) : Fold(InOutContinuationLines);
			if (Chomping != EBlockChomping::Strip && !OutValue.IsEmpty())
			{
				OutValue.Append(TEXT("\n"));
			}
			if (Chomping == EBlockChomping::Keep && !OutValue.IsEmpty())
			{
				for (int32 Index = 0; Index < TrailingEmptyLineCount; ++Index)
				{
					OutValue.Append(TEXT("\n"));
				}
			}
			return true;
		}

		if (InOutContinuationLines.IsEmpty())
		{
			return TryUnquote(StripPlainScalarComment(InlineValue), OutValue);
		}

		// A plain scalar continued on more indented lines folds the same way a '>' block does.
		Dedent(InOutContinuationLines);
		const bool bQuotedScalar = InlineValue.StartsWith(TEXT("'"), ESearchCase::CaseSensitive) || InlineValue.StartsWith(TEXT("\""), ESearchCase::CaseSensitive);
		TArray<FString> AllLines;
		AllLines.Reserve(InOutContinuationLines.Num() + 1);
		if (!InlineValue.IsEmpty())
		{
			const FString ScalarLine = bQuotedScalar ? InlineValue : StripPlainScalarComment(InlineValue);
			if (!ScalarLine.IsEmpty())
			{
				AllLines.Add(ScalarLine);
			}
		}
		for (const FString& ContinuationLine : InOutContinuationLines)
		{
			const FString ScalarLine = bQuotedScalar ? ContinuationLine : StripPlainScalarComment(ContinuationLine);
			if (bQuotedScalar || !ScalarLine.IsEmpty() || IsBlank(ContinuationLine))
			{
				AllLines.Add(ScalarLine);
			}
		}
		const FString Folded = Fold(AllLines).TrimStartAndEnd();
		return TryUnquote(bQuotedScalar ? StripPlainScalarComment(Folded) : Folded, OutValue);
	}

	bool TryParseCapabilityMarkdown(const FString& FileContents, FCapabilityMarkdownFile& OutFile, bool bIncludeBody)
	{
		OutFile = {};
		TArray<FString> Lines;
		FileContents.ParseIntoArrayLines(Lines, /*bCullEmpty*/ false);
		// A YAML document delimiter must begin the line. Trimming the start would accept an indented one.
		if (Lines.IsEmpty() || Lines[0].TrimEnd() != FrontmatterDelimiter)
		{
			return false;
		}

		int32 ClosingIndex = INDEX_NONE;
		for (int32 Index = 1; Index < Lines.Num(); ++Index)
		{
			// Only the end is trimmed, so an indented `---` inside a block scalar stays content, not a delimiter.
			const FString Trimmed = Lines[Index].TrimEnd();
			if (Trimmed == FrontmatterDelimiter || Trimmed == FrontmatterTerminator)
			{
				ClosingIndex = Index;
				break;
			}
		}
		if (ClosingIndex == INDEX_NONE)
		{
			return false;
		}

		int32 FirstBodyLine = ClosingIndex + 1;
		while (FirstBodyLine < Lines.Num() && IsBlank(Lines[FirstBodyLine]))
		{
			++FirstBodyLine;
		}
		if (bIncludeBody)
		{
			const TArrayView<const FString> BodyLines(Lines.GetData() + FirstBodyLine, Lines.Num() - FirstBodyLine);
			OutFile.Body = FString::Join(BodyLines, TEXT("\n"));
		}

		int32 Index = 1;
		while (Index < ClosingIndex)
		{
			const FString Line = Lines[Index];
			++Index;
			if (IsBlank(Line) || Line.TrimStart().StartsWith(TEXT("#"), ESearchCase::CaseSensitive) || GetIndentation(Line) != 0)
			{
				continue;
			}

			int32 ColonIndex = INDEX_NONE;
			if (!Line.FindChar(TEXT(':'), ColonIndex))
			{
				return false;
			}
			const FString Key = Line.Left(ColonIndex).TrimStartAndEnd();
			const FString InlineValue = Line.RightChop(ColonIndex + 1).TrimStartAndEnd();
			const bool bSupportedField = Key == TEXT("name") || Key == TEXT("description");
			if (!bSupportedField)
			{
				while (Index < ClosingIndex && (IsBlank(Lines[Index]) || GetIndentation(Lines[Index]) != 0))
				{
					++Index;
				}
				continue;
			}
			if (!IsValidBlockHeader(InlineValue))
			{
				return false;
			}

			TArray<FString> ContinuationLines;
			while (Index < ClosingIndex)
			{
				const FString& NextLine = Lines[Index];
				if (IsBlank(NextLine))
				{
					ContinuationLines.Add(FString());
					++Index;
					continue;
				}
				if (GetIndentation(NextLine) == 0)
				{
					break;
				}
				ContinuationLines.Add(NextLine);
				++Index;
			}
			if (!Key.IsEmpty())
			{
				if (OutFile.Fields.Contains(Key))
				{
					return false;
				}
				FString Value;
				if (!TryBuildScalar(InlineValue, ContinuationLines, Value))
				{
					return false;
				}
				OutFile.Fields.Add(Key, MoveTemp(Value));
			}
		}

		return true;
	}
}
