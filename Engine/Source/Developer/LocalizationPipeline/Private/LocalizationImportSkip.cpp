// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationImportSkip.h"

#include "LocInfoFile.h"
#include "Misc/Char.h"
#include "Misc/CString.h"

namespace UE::Localization::Pipeline
{

namespace Private
{
	/** One of the revisions recorded for a step, or empty when that is undefined. */
	static FString ReadStepRevision(const FString& LocInfoPath, const TCHAR* StepName, UE::Localization::LocInfo::EStepRevisions Revision)
	{
		FString StepRevision;
		FString UnusedReason;
		UE::Localization::LocInfo::ReadStepRevision(LocInfoPath, StepName, Revision, StepRevision, UnusedReason);
		return StepRevision;
	}

	/** Reads a revision as a number only when it is one, as UAT's long.TryParse does. LexTryParseString would read
	 * "3f9a" as 3, which compares a revision that is not a number as if it were. */
	static bool TryParseRevisionNumber(const FString& Revision, int64& OutNumber)
	{
		const FString Trimmed = Revision.TrimStartAndEnd();
		const int32 FirstDigit = (Trimmed.StartsWith(TEXT("-")) || Trimmed.StartsWith(TEXT("+"))) ? 1 : 0;
		if (Trimmed.Len() <= FirstDigit)
		{
			return false;
		}

		for (int32 CharIndex = FirstDigit; CharIndex < Trimmed.Len(); ++CharIndex)
		{
			if (!FChar::IsDigit(Trimmed[CharIndex]))
			{
				return false;
			}
		}

		// More digits than an int64 holds would wrap rather than fail
		const int32 NumDigits = Trimmed.Len() - FirstDigit;
		if (NumDigits > 18)
		{
			return false;
		}

		OutNumber = FCString::Atoi64(*Trimmed);
		return true;
	}
}

TOptional<FString> FindUnimportedDownload(const FString& LocInfoPath)
{
	namespace LocInfo = UE::Localization::LocInfo;

	const FString ImportRevision = Private::ReadStepRevision(LocInfoPath, LocInfo::StepNames::Import, LocInfo::EStepRevisions::LastSucceeded);
	if (ImportRevision.IsEmpty())
	{
		return FString(TEXT("no import has recorded a success yet"));
	}

	// An import that changed the archives after its last success failed part way, and may have left them partial
	int64 ImportSucceededChange = 0;
	int64 ImportChangedChange = 0;
	const FString ImportChangedRevision = Private::ReadStepRevision(LocInfoPath, LocInfo::StepNames::Import, LocInfo::EStepRevisions::LastChanged);
	if (!ImportChangedRevision.IsEmpty()
		&& (!Private::TryParseRevisionNumber(ImportRevision, ImportSucceededChange) || !Private::TryParseRevisionNumber(ImportChangedRevision, ImportChangedChange) || ImportChangedChange > ImportSucceededChange))
	{
		return FString::Printf(TEXT("the last import, at %s, failed after the last one to succeed at %s"), *ImportChangedRevision, *ImportRevision);
	}

	// Intentional, same as UAT (FindUnimportedDownload): gathers are not considered here. A run that gathers keeps every
	// import before this is asked. A gather run separately since the last import is a known gap in both paths, to close
	// in both together.
	const FString DownloadRevision = Private::ReadStepRevision(LocInfoPath, LocInfo::StepNames::Download, LocInfo::EStepRevisions::LastChanged);
	if (DownloadRevision.IsEmpty())
	{
		return TOptional<FString>();
	}

	int64 ImportChange = 0;
	int64 DownloadChange = 0;
	if (!Private::TryParseRevisionNumber(ImportRevision, ImportChange) || !Private::TryParseRevisionNumber(DownloadRevision, DownloadChange))
	{
		return FString::Printf(TEXT("its last import at %s and last downloaded change at %s cannot be compared"), *ImportRevision, *DownloadRevision);
	}

	if (ImportChange < DownloadChange)
	{
		return FString::Printf(TEXT("the translations downloaded at %s have not been imported, as the last import to succeed was at %s"), *DownloadRevision, *ImportRevision);
	}

	return TOptional<FString>();
}

}
