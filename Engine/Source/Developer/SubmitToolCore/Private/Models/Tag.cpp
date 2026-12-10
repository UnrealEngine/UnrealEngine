// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "Models/Tag.h"
#include "Misc/StringBuilder.h"
#include "Logging/SubmitToolLog.h"
#include "Internationalization/Regex.h"

namespace
{
	// FString::operator== is case insensitive, so comparing the arrays directly would treat a case-only
	// edit as no change at all.
	bool TagValuesEqual(const TArray<FString>& InLhs, const TArray<FString>& InRhs)
	{
		if(InLhs.Num() != InRhs.Num())
		{
			return false;
		}

		for(int32 Index = 0; Index < InLhs.Num(); ++Index)
		{
			if(!InLhs[Index].Equals(InRhs[Index], ESearchCase::CaseSensitive))
			{
				return false;
			}
		}

		return true;
	}
}

FTag::FTag(const FTagDefinition& def, size_t start) : Definition(def), StartPos(start)
{
	for(const TCHAR& c : Definition.ValueDelimiter)
	{
		int idx = SplittedDelims.Add(FString::Chr(c));
		Delimiters.Add(*SplittedDelims[idx]);
	}
}

FString FTag::GetFullTag() const
{
	TStringBuilder<256> strBuilder;

	strBuilder.AppendChar('\n');
	strBuilder.Append(TagKeyValue.IsEmpty() ? Definition.TagId : TagKeyValue);

	if(TagValues.Num() > 0)
	{
		strBuilder.AppendChar(' ');

		for(size_t i = 0; i < TagValues.Num(); ++i)
		{
			if(i != 0)
			{
				strBuilder.Append(Definition.ValueDelimiter);
			}
			strBuilder.Append(TagValues[i]);
		}
	}

	return strBuilder.ToString();
}

FString FTag::GetParsePattern() const
{
	// regex pattern example, replacing tag, delimiter and min/maxvalues
	// (?:(?:\r\n|\r|\n)?TAGID(?= |\n|$))( +(?:[DELIMITERS]*(?!#)(?:[\w!"\$-\/\:-\@\[-\`\{-\~]+)){MINVALUES,MAXVALUES})?
	// (?:(?:\r\n|\r|\n)?#jira(?= |\n|$))( +(?:[, ]*(?!#)(?:[\w!"\$-\/\:-\@\[-\`\{-\~]+)){1,256})?
	const FString TagIdParse = Definition.RegexParseOverride.IsEmpty() ? Definition.GetTagId() : Definition.RegexParseOverride;
	return "(?:(?:\\r\\n|\\r|\\n)?(" + TagIdParse + ")(?= |\n|$))( +(?:[" + Definition.ValueDelimiter + "]*(?!#)(?:[\\w!\"\\$-\\/\\:-\\@\\[-\\`\\{-\\~]+)){" + FString::FromInt(Definition.MinValues) + "," + FString::FromInt(Definition.MaxValues) + "})?";
}

const FRegexPattern& FTag::GetCompiledParsePattern() const
{
	if(!CachedParsePattern.IsSet())
	{
		CachedParsePattern.Emplace(GetParsePattern(), ERegexPatternFlags::CaseInsensitive);
	}

	return CachedParsePattern.GetValue();
}

bool FTag::HasValidSpan(const FString& InDescription) const
{
	const size_t DescriptionLen = static_cast<size_t>(InDescription.Len());
	if(!IsEnabled() || StartPos > DescriptionLen || LastSize > DescriptionLen - StartPos)
	{
		return false;
	}

	// The text at StartPos must parse as this tag - a prefix check would accept a longer id sharing the prefix
	const FString TextFromSpanStart = InDescription.Mid(static_cast<int32>(StartPos));
	FRegexMatcher Regex = FRegexMatcher(GetCompiledParsePattern(), TextFromSpanStart);
	if(!Regex.FindNext() || Regex.GetMatchBeginning() != 0)
	{
		return false;
	}

	const size_t MatchEnd = static_cast<size_t>(Regex.GetMatchEnding());
	if(MatchEnd == LastSize)
	{
		return true;
	}

	// Applied tag text can hold value characters the pattern won't consume (e.g. '#'), ending the
	// match short of LastSize. Accept if the remainder stays on this line and the span ends at a line boundary
	if(MatchEnd > LastSize)
	{
		return false;
	}

	for(int32 Idx = static_cast<int32>(MatchEnd); Idx < static_cast<int32>(LastSize); ++Idx)
	{
		if(TextFromSpanStart[Idx] == TCHAR('\n') || TextFromSpanStart[Idx] == TCHAR('\r'))
		{
			return false;
		}
	}

	const int32 CharAfterSpan = static_cast<int32>(LastSize);
	return CharAfterSpan == TextFromSpanStart.Len()
		|| TextFromSpanStart[CharAfterSpan] == TCHAR('\n')
		|| TextFromSpanStart[CharAfterSpan] == TCHAR('\r');
}

bool FTag::ParseTag(const FString& source)
{
	// Parsing runs on every description keystroke, so only broadcast when the values or enabled state
	// change. Positions are deliberately not compared - they shift when the user types earlier on.
	const bool bWasEnabled = IsEnabled();
	const TArray<FString> PreviousValues = TagValues;

	FRegexMatcher Regex = FRegexMatcher(GetCompiledParsePattern(), source);
	bool Match = Regex.FindNext();
	if(Match)
	{
		bIsDirty = false;
		StartPos = Regex.GetMatchBeginning();
		LastSize = Regex.GetMatchEnding() - Regex.GetMatchBeginning();

		UE_LOGF(LogSubmitToolDebug, Verbose, "Start: %d", Regex.GetMatchBeginning());
		UE_LOGF(LogSubmitToolDebug, Verbose, "Regex matched: %ls", *Regex.GetCaptureGroup(0));

		TagKeyValue = Regex.GetCaptureGroup(1).TrimStartAndEnd();
		const FString Capture = Regex.GetCaptureGroup(2).TrimStart();
		Capture.ParseIntoArray(TagValues, Delimiters.GetData(), SplittedDelims.Num());

		for(const FString& Value : TagValues)
		{
			UE_LOGF(LogSubmitToolDebug, Verbose, "Captured Value: %ls", *Value);
		}

		UE_LOGF(LogSubmitToolDebug, Verbose, "End: %d", Regex.GetMatchEnding());
	}
	else
	{
		Reset();
	}

	// Every registered tag parses on every keystroke, so only the one that moved is worth a line.
	const bool bChanged = bWasEnabled != IsEnabled() || !TagValuesEqual(PreviousValues, TagValues);
	if(bChanged)
	{
		if(Match)
		{
			UE_LOGF(LogSubmitToolDebug, Log, "Tag %ls now [%ls]", *Definition.GetTagId(), *FString::Join(TagValues, TEXT(", ")));
		}
		else if(bWasEnabled)
		{
			UE_LOGF(LogSubmitToolDebug, Log, "Tag %ls removed from the description", *Definition.GetTagId());
		}
	}

	if(OnTagUpdated.IsBound() && bChanged)
	{
		OnTagUpdated.Broadcast(*this);
	}
	return Match;
}

void FTag::SetValues(const FString& valuesText)
{
	const TArray<FString> PreviousValues = TagValues;

	bIsDirty = true;
	TagValues.Empty();
	valuesText.ParseIntoArray(TagValues, Delimiters.GetData(), SplittedDelims.Num());
	ValidationState = ETagState::Unchecked;

	if(OnTagUpdated.IsBound() && !TagValuesEqual(PreviousValues, TagValues))
	{
		OnTagUpdated.Broadcast(*this);
	}
}

FString FTag::GetValuesText() const
{
	TStringBuilder<256> strBuilder;
	for(size_t i = 0; i < TagValues.Num(); ++i)
	{
		if(i != 0)
		{
			strBuilder.Append(Definition.ValueDelimiter);
		}
		strBuilder.Append(TagValues[i]);
	}

	return strBuilder.ToString();
}

void FTag::SetValues(const TArray<FString>& InValues)
{
	const TArray<FString> PreviousValues = TagValues;

	bIsDirty = true;
	this->TagValues = InValues;

	for(size_t i = 0; i<TagValues.Num();++i)
	{
		bool removedChar;
		do
		{
			removedChar = false;
			for(const FString& Delim : SplittedDelims)
			{
				bool localRemoved;
				do
				{
					TagValues[i].TrimCharInline(Delim[0], &localRemoved);
					removedChar |= localRemoved;
				} while(localRemoved);
			}
		} while(removedChar);
	}

	if(OnTagUpdated.IsBound() && !TagValuesEqual(PreviousValues, TagValues))
	{
		OnTagUpdated.Broadcast(*this);
	}
}

void FTag::SetValues(TArray<FString>&& InValues)
{
	const TArray<FString> PreviousValues = TagValues;

	bIsDirty = true;
	this->TagValues = MoveTemp(InValues);

	for(size_t i = 0; i<TagValues.Num();++i)
	{
		bool removedChar;
		do
		{
			removedChar = false;
			for(const FString& Delim : SplittedDelims)
			{
				bool localRemoved;
				do
				{
					TagValues[i].TrimCharInline(Delim[0], &localRemoved);
					removedChar |= localRemoved;
				} while(localRemoved);
			}
		} while(removedChar);
	}

	if(OnTagUpdated.IsBound() && !TagValuesEqual(PreviousValues, TagValues))
	{
		OnTagUpdated.Broadcast(*this);
	}
}

const TArray<FString> FTag::GetValues(bool bEvenIfDisabled) const
{
	if(IsEnabled() || bEvenIfDisabled)
	{
		return TagValues;
	}
	else
	{
		return TArray<FString>();
	}
}

const FTagValidationConfig& FTag::GetCurrentValidationConfig(const TArray<FSCFileRef>& InFiles) const
{
	if(Definition.ValidationOverrides.Num() != 0)
	{
		for(const FTagValidationOverride& ValidationOverride : Definition.ValidationOverrides)
		{
			FRegexPattern RegexPattern = FRegexPattern(ValidationOverride.RegexPath, ERegexPatternFlags::CaseInsensitive);
			for(const FSCFileRef& File : InFiles)
			{
				FRegexMatcher Regex = FRegexMatcher(RegexPattern, File->GetDepotPath());
				if(Regex.FindNext())
				{
					return ValidationOverride.ConfigOverride;
				}
			}
		}
	}

	return Definition.Validation;
}
