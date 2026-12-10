// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Commandlets/RecordLocalizationStepRevisionCommandlet.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "LocalizationSourceControlUtil.h"
#include "LocInfoFile.h"
#include "Logging/LogMacros.h"
#include "Misc/FileHelper.h"
#include "Templates/SharedPointer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RecordLocalizationStepRevisionCommandlet)

DEFINE_LOG_CATEGORY_STATIC(LogRecordLocalizationStepRevisionCommandlet, Log, All);

namespace RecordLocalizationStepRevisionCommandlet
{
	/** In place of the revisions to record, forgets every revision recorded for the step */
	static constexpr const TCHAR* ClearRevisions = TEXT("Clear");
}

int32 URecordLocalizationStepRevisionCommandlet::Main(const FString& Params)
{
	TArray<FString> Tokens;
	TArray<FString> Switches;
	TMap<FString, FString> ParamVals;
	UCommandlet::ParseCommandLine(*Params, Tokens, Switches, ParamVals);

	// Only needed by the records that set a revision; a record that clears a step needs none
	const FString Revision = ParamVals.FindRef(TEXT("Revision"));

	const FString RecordListPath = ParamVals.FindRef(TEXT("RecordList"));
	TArray<FString> RecordLines;
	if (RecordListPath.IsEmpty() || !FFileHelper::LoadFileToStringArray(RecordLines, *RecordListPath))
	{
		UE_LOGF(LogRecordLocalizationStepRevisionCommandlet, Error, "Could not read the record list '%ls'. Pass it with -RecordList.", *RecordListPath);
		return -1;
	}

	TSharedPtr<FLocalizationSCC> SourceControlInfo;
	if (Switches.Contains(TEXT("EnableSCC")))
	{
		SourceControlInfo = MakeShared<FLocalizationSCC>();

		FText SCCErrorStr;
		if (!SourceControlInfo->IsReady(SCCErrorStr))
		{
			UE_LOGF(LogRecordLocalizationStepRevisionCommandlet, Error, "Revision Control error: %ls", *SCCErrorStr.ToString());
			return -1;
		}
	}
	const TSharedRef<ILocFileNotifies> LocFileNotifies = MakeShared<FLocFileSCCNotifies>(SourceControlInfo);

	bool bRecordedEverything = true;
	for (const FString& RecordLine : RecordLines)
	{
		if (RecordLine.IsEmpty())
		{
			continue;
		}

		TArray<FString> RecordFields;
		RecordLine.ParseIntoArray(RecordFields, TEXT("\t"), /*CullEmpty*/false);
		if (RecordFields.Num() != 3 || !UE::Localization::LocInfo::IsStepName(RecordFields[0]) || RecordFields[2].IsEmpty())
		{
			UE_LOGF(LogRecordLocalizationStepRevisionCommandlet, Error, "Malformed record '%ls': expected a step name, the revisions to record and a localization info file path, separated by tabs.", *RecordLine);
			bRecordedEverything = false;
			continue;
		}

		const FString& StepName = RecordFields[0];
		const FString& LocInfoPath = RecordFields[2];
		if (RecordFields[1] == RecordLocalizationStepRevisionCommandlet::ClearRevisions)
		{
			if (UE::Localization::LocInfo::ClearStepRevisions(LocInfoPath, StepName, LocFileNotifies))
			{
				UE_LOGF(LogRecordLocalizationStepRevisionCommandlet, Display, "Cleared the %ls step's revisions in %ls.", *StepName, *LocInfoPath);
			}
			else
			{
				UE_LOGF(LogRecordLocalizationStepRevisionCommandlet, Error, "Failed to clear the %ls step's revisions in %ls.", *StepName, *LocInfoPath);
				bRecordedEverything = false;
			}
			continue;
		}

		UE::Localization::LocInfo::EStepRevisions StepRevisions = UE::Localization::LocInfo::EStepRevisions::None;
		if (!UE::Localization::LocInfo::TryParseStepRevisions(RecordFields[1], StepRevisions))
		{
			UE_LOGF(LogRecordLocalizationStepRevisionCommandlet, Error, "Malformed record '%ls': the revisions to record must be LastSucceeded, LastChanged, both, or %ls.", *RecordLine, RecordLocalizationStepRevisionCommandlet::ClearRevisions);
			bRecordedEverything = false;
			continue;
		}

		if (Revision.IsEmpty())
		{
			UE_LOGF(LogRecordLocalizationStepRevisionCommandlet, Error, "No revision to record for '%ls'. Pass it with -Revision.", *RecordLine);
			bRecordedEverything = false;
			continue;
		}

		bRecordedEverything &= UE::Localization::LocInfo::RecordStepRevision(LocInfoPath, StepName, Revision, StepRevisions, LocFileNotifies);
	}

	return bRecordedEverything ? 0 : -1;
}
