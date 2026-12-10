// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationConfigFileWriter.h"

#include "Logging/LogMacros.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogLocalizationConfigFile, Log, All);

namespace UE::Localization::Pipeline
{

namespace Private
{
	/** The character a line starts with for each action, or none for a plain Set. */
	static const TCHAR* GetActionPrefix(const EConfigLineAction Action)
	{
		switch (Action)
		{
		case EConfigLineAction::Add:
			return TEXT("+");
		case EConfigLineAction::RemoveKey:
			return TEXT("!");
		case EConfigLineAction::RemoveKeyValue:
			return TEXT("-");
		default:
			return TEXT("");
		}
	}
}

void FConfigFileSection::AddValue(const FString& Key, const FString& Value)
{
	// An empty key or value writes a line that says nothing, and an empty value would read back as a
	// deliberate blank rather than as absent.
	if (Key.IsEmpty() || Value.IsEmpty())
	{
		return;
	}

	Lines.Add(FConfigFileLine{ EConfigLineAction::Set, Key, Value });
}

void FConfigFileSection::AddValue(const FString& Key, const bool bValue)
{
	if (Key.IsEmpty())
	{
		return;
	}

	Lines.Add(FConfigFileLine{ EConfigLineAction::Set, Key, bValue ? TEXT("true") : TEXT("false") });
}

void FConfigFileSection::AddValues(const FString& Key, const TConstArrayView<FString> Values)
{
	for (const FString& Value : Values)
	{
		AddValue(Key, Value);
	}
}

FConfigFileSection& FLocalizationConfigFile::FindOrAddSection(const FString& SectionName)
{
	if (FConfigFileSection* ExistingSection = Sections.FindByPredicate([&SectionName](const FConfigFileSection& Section)
		{
			return Section.Name == SectionName;
		}))
	{
		return *ExistingSection;
	}

	FConfigFileSection& NewSection = Sections.AddDefaulted_GetRef();
	NewSection.Name = SectionName;
	return NewSection;
}

bool FLocalizationConfigFile::Load(const FString& FilePath)
{
	Sections.Reset();

	TArray<FString> FileLines;
	if (!FFileHelper::LoadFileToStringArray(FileLines, *FilePath))
	{
		UE_LOGF(LogLocalizationConfigFile, Error, "Could not read the localization config file '%ls'.", *FilePath);
		return false;
	}

	Name = FPaths::GetCleanFilename(FilePath);

	// Line by line, as UAT's reader reads a template. Brace-delimited values spread over several lines are not supported
	// in templates by either: put such a value on one line.
	FConfigFileSection* CurrentSection = nullptr;
	for (int32 LineIndex = 0; LineIndex < FileLines.Num(); ++LineIndex)
	{
		FString Line = FileLines[LineIndex].TrimStartAndEnd();

		// A trailing backslash joins the next line on directly, with no space added, as UAT's reader joins it. The
		// backslash itself is dropped, or the writer would turn it into a slash inside the value.
		while (Line.EndsWith(TEXT("\\")) && LineIndex + 1 < FileLines.Num())
		{
			Line.LeftChopInline(1);
			Line += FileLines[++LineIndex];
			Line.TrimEndInline();
		}

		if (Line.IsEmpty() || Line.StartsWith(TEXT(";")) || Line.StartsWith(TEXT("//")))
		{
			continue;
		}

		if (Line.StartsWith(TEXT("[")))
		{
			// A header that does not close, such as one with a comment after it, opens no section, so what follows it is
			// dropped rather than added to the section before, as UAT's reader does
			CurrentSection = Line.EndsWith(TEXT("]")) ? &FindOrAddSection(Line.Mid(1, Line.Len() - 2)) : nullptr;
			continue;
		}

		// A key/value line outside any section has nothing to belong to, so there is nothing to keep.
		if (!CurrentSection)
		{
			continue;
		}

		EConfigLineAction Action = EConfigLineAction::Set;
		if (Line.StartsWith(TEXT("+")))
		{
			Action = EConfigLineAction::Add;
			Line.RightChopInline(1);
		}
		else if (Line.StartsWith(TEXT("!")))
		{
			Action = EConfigLineAction::RemoveKey;
			Line.RightChopInline(1);
		}
		else if (Line.StartsWith(TEXT("-")))
		{
			Action = EConfigLineAction::RemoveKeyValue;
			Line.RightChopInline(1);
		}

		FString Key;
		FString Value;
		if (!Line.Split(TEXT("="), &Key, &Value))
		{
			// Removing a key needs no value
			if (Action == EConfigLineAction::RemoveKey && !Line.TrimStartAndEnd().IsEmpty())
			{
				CurrentSection->Lines.Add(FConfigFileLine{ Action, Line.TrimStartAndEnd(), FString() });
			}
			continue;
		}

		// A line with no key says nothing, and UAT's reader rejects it
		Key.TrimStartAndEndInline();
		if (Key.IsEmpty())
		{
			continue;
		}

		// Quotes around a value are dropped, as UAT drops them when it copies a template. This mimics UAT for now rather
		// than doing better: it loses a value they protect, such as OutputKeys="{FieldPath}", in both paths alike.
		Value.TrimStartAndEndInline();
		if (Value.Len() >= 2 && Value.StartsWith(TEXT("\"")) && Value.EndsWith(TEXT("\"")))
		{
			Value = Value.Mid(1, Value.Len() - 2);
		}

		CurrentSection->Lines.Add(FConfigFileLine{ Action, MoveTemp(Key), MoveTemp(Value) });
	}

	return true;
}

FLocalizationConfigFile FLocalizationConfigFile::ReplacePlaceholders(const TMap<FString, FString>& Replacements) const
{
	FLocalizationConfigFile Copy = *this;

	if (Replacements.IsEmpty())
	{
		return Copy;
	}

	for (FConfigFileSection& Section : Copy.Sections)
	{
		for (FConfigFileLine& Line : Section.Lines)
		{
			for (const TTuple<FString, FString>& Replacement : Replacements)
			{
				Line.Value.ReplaceInline(*Replacement.Key, *Replacement.Value, ESearchCase::CaseSensitive);
			}
		}
	}

	return Copy;
}

bool FLocalizationConfigFile::Write(const FString& FilePath) const
{
	FString FileContents;

	for (const FConfigFileSection& Section : Sections)
	{
		FileContents += FString::Printf(TEXT("[%s]") LINE_TERMINATOR, *Section.Name);

		for (const FConfigFileLine& Line : Section.Lines)
		{
			// Every value, on purpose, as UAT's writer does: a localization config holds paths and names, and no escapes
			FileContents += FString::Printf(TEXT("%s%s=%s") LINE_TERMINATOR,
				Private::GetActionPrefix(Line.Action),
				*Line.Key,
				*Line.Value.Replace(TEXT("\\"), TEXT("/")));
		}

		FileContents += LINE_TERMINATOR;
	}

	// UTF-8 without a byte order mark, as UAT writes it, whatever the content
	if (!FFileHelper::SaveStringToFile(FileContents, *FilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		UE_LOGF(LogLocalizationConfigFile, Error, "Could not write the localization config file '%ls'.", *FilePath);
		return false;
	}

	return true;
}

}
