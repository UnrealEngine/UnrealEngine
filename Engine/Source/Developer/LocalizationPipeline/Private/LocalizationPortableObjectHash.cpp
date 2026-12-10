// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationPortableObjectHash.h"

#include "HAL/FileManager.h"
#include "LocalizationFileUtil.h"
#include "LocalizationProjectInfo.h"
#include "Logging/LogMacros.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "String/ParseLines.h"

DEFINE_LOG_CATEGORY_STATIC(LogLocalizationPortableObjectHash, Log, All);

namespace UE::Localization::Pipeline
{

bool PortableObjectHasSourceStrings(const FString& FilePath)
{
	TArray<FString> Lines;
	if (!FFileHelper::LoadFileToStringArray(Lines, *FilePath))
	{
		return false;
	}

	int32 MsgIdCount = 0;
	for (const FString& Line : Lines)
	{
		if (Line.StartsWith(TEXT("msgid \""), ESearchCase::CaseSensitive) && ++MsgIdCount > 1)
		{
			return true;
		}
	}

	return false;
}

FMD5Hash HashPortableObjectFile(const FString& FilePath)
{
	TArray<FString> Lines;
	if (!FFileHelper::LoadFileToStringArray(Lines, *FilePath))
	{
		UE_LOGF(LogLocalizationPortableObjectHash, Warning, "Could not read '%ls' to hash it. It will be treated as changed.", *FilePath);
		return FMD5Hash();
	}

	FMD5 Md5;

	bool bHasParsedHeader = false;
	for (const FString& Line : Lines)
	{
		if (!bHasParsedHeader)
		{
			// The header runs to the first blank line, and carries the export timestamp, so none of it counts.
			bHasParsedHeader = Line.IsEmpty();
			continue;
		}

		// Hash the UTF-8 bytes of the line without its terminator, so a file's hash does not depend on whether it was
		// written with CRLF or LF. Intentional, same as UAT (GetPOFileHashes): no separator between lines, so text split
		// into lines differently hashes the same. Both paths must agree on which files changed.
		FTCHARToUTF8 LineUtf8(*Line);
		Md5.Update(reinterpret_cast<const uint8*>(LineUtf8.Get()), LineUtf8.Length());
	}

	FMD5Hash Hash;
	Hash.Set(Md5);
	return Hash;
}

namespace Private
{
	/** Whether a PO entry is the header: the one with an empty msgid and no context. */
	static bool IsPortableObjectHeader(const TArray<FStringView>& EntryLines)
	{
		const int32 MsgIdIndex = EntryLines.IndexOfByPredicate([](FStringView Line) { return Line.StartsWith(TEXTVIEW("msgid "), ESearchCase::CaseSensitive); });
		if (MsgIdIndex == INDEX_NONE || EntryLines.ContainsByPredicate([](FStringView Line) { return Line.StartsWith(TEXTVIEW("msgctxt"), ESearchCase::CaseSensitive); }))
		{
			return false;
		}

		// A msgid written as "" and continued on the following lines is not empty
		const bool bIsEmptyMsgId = EntryLines[MsgIdIndex].TrimStartAndEnd() == TEXTVIEW("msgid \"\"");
		const bool bIsContinued = EntryLines.IsValidIndex(MsgIdIndex + 1) && EntryLines[MsgIdIndex + 1].TrimStart().StartsWith(TEXT('"'));
		return bIsEmptyMsgId && !bIsContinued;
	}
}

FMD5Hash HashPortableObjectContent(FStringView Contents)
{
	FMD5 Md5;
	FString LogicalLine;
	bool bHasLogicalLine = false;

	auto HashLogicalLine = [&Md5, &LogicalLine]()
	{
		LogicalLine.AppendChar(TEXT('\n'));
		FTCHARToUTF8 LogicalLineUtf8(*LogicalLine);
		Md5.Update(reinterpret_cast<const uint8*>(LogicalLineUtf8.Get()), LogicalLineUtf8.Length());
	};

	auto AddLine = [&LogicalLine, &bHasLogicalLine, &HashLogicalLine](FStringView Line)
	{
		// A line holding only a quoted string continues the string on the line before it
		const FStringView TrimmedLine = Line.TrimStartAndEnd();
		const bool bContinuesString = bHasLogicalLine && TrimmedLine.Len() >= 2 && TrimmedLine.StartsWith(TEXT('"')) && TrimmedLine.EndsWith(TEXT('"'))
			&& LogicalLine.EndsWith(TEXT("\""), ESearchCase::CaseSensitive);
		if (bContinuesString)
		{
			LogicalLine.LeftChopInline(1);
			LogicalLine.Append(TrimmedLine.RightChop(1));
			return;
		}

		if (bHasLogicalLine)
		{
			HashLogicalLine();
		}
		LogicalLine = Line;
		bHasLogicalLine = true;
	};

	// Intentional, same as UAT (HashPortableObjectContent): a final newline, or its absence, does not change the hash.
	// The exporter always ends the file with one, and both paths compare downloads the same way.
	// The first entry is held back until we know whether it is the header, which is left out
	TArray<FStringView> FirstEntry;
	bool bIsInFirstEntry = true;
	UE::String::ParseLines(Contents, [&FirstEntry, &bIsInFirstEntry, &AddLine](FStringView Line)
	{
		if (bIsInFirstEntry)
		{
			if (!Line.IsEmpty())
			{
				FirstEntry.Add(Line);
				return;
			}

			bIsInFirstEntry = false;
			if (Private::IsPortableObjectHeader(FirstEntry))
			{
				return;
			}
			for (FStringView EntryLine : FirstEntry)
			{
				AddLine(EntryLine);
			}
		}

		AddLine(Line);
	});

	if (bIsInFirstEntry && !Private::IsPortableObjectHeader(FirstEntry))
	{
		for (FStringView EntryLine : FirstEntry)
		{
			AddLine(EntryLine);
		}
	}
	if (bHasLogicalLine)
	{
		HashLogicalLine();
	}

	FMD5Hash Hash;
	Hash.Set(Md5);
	return Hash;
}

FPortableObjectHashes HashPortableObjectFiles(const TArray<FLocalizationBatch>& Batches, const FString& ProjectRoot)
{
	FPortableObjectHashes Hashes;

	for (const FLocalizationBatch& Batch : Batches)
	{
		const FString LocalizationPath = ProjectRoot / Batch.LocalizationTargetDirectory / TEXT("Content") / TEXT("Localization");
		if (!IFileManager::Get().DirectoryExists(*LocalizationPath))
		{
			continue;
		}

		TArray<FString> PortableObjectFiles;
		IFileManager::Get().FindFilesRecursive(PortableObjectFiles, *LocalizationPath, TEXT("*.po"), /*Files*/true, /*Directories*/false);

		for (const FString& PortableObjectFile : PortableObjectFiles)
		{
			// A dry run keeps the _dryrun files it wrote, which revision control must never pick up as new PO files
			if (FPaths::GetBaseFilename(PortableObjectFile).EndsWith(UE::Localization::FileUtil::DryRunSuffix))
			{
				continue;
			}

			Hashes.Add(PortableObjectFile, HashPortableObjectFile(PortableObjectFile));
		}
	}

	return Hashes;
}

// Only the files there now: a .po removed during the run, such as a stale platform's, is not reported, as UAT's finalize
// does not report it either. The job opens those deletions itself.
TArray<FPortableObjectChange> ComparePortableObjectHashes(const FPortableObjectHashes& InitialHashes, const FPortableObjectHashes& CurrentHashes)
{
	TArray<FPortableObjectChange> Changes;
	Changes.Reserve(CurrentHashes.Num());

	for (const TTuple<FString, FMD5Hash>& CurrentHash : CurrentHashes)
	{
		FPortableObjectChange& Change = Changes.AddDefaulted_GetRef();
		Change.FilePath = CurrentHash.Key;

		const FMD5Hash* InitialHash = InitialHashes.Find(CurrentHash.Key);
		if (!InitialHash)
		{
			Change.Change = EPortableObjectChange::Added;
		}
		else if (*InitialHash == CurrentHash.Value && CurrentHash.Value.IsValid())
		{
			Change.Change = EPortableObjectChange::Unchanged;
		}
		else
		{
			// An unreadable file on either side hashes invalid, which lands here: better to record a change
			// that did not happen than to drop one that did.
			Change.Change = EPortableObjectChange::Modified;
		}
	}

	return Changes;
}

}
