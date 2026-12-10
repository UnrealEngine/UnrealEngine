// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocInfoFile.h"

#include "Containers/Map.h"
#include "JsonUtils/RapidJsonUtils.h"
#include "LocTextHelper.h"
#include "LocalizationFileUtil.h"
#include "Logging/LogMacros.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogLocalizationInfo, Log, All);

namespace UE::Localization::LocInfo
{
	/**
	 * Format version of the localization info file; bump it when making a change that readers of this version can't handle.
	 * Version 1, which recorded a single gather revision, isn't read.
	 */
	constexpr int32 FormatVersion = 2;

	/** Fields of the localization info file */
	constexpr const TCHAR* FormatVersionField = TEXT("FormatVersion");
	constexpr const TCHAR* StepsField = TEXT("Steps");
	constexpr const TCHAR* LastSucceededField = TEXT("LastSucceeded");
	constexpr const TCHAR* LastChangedField = TEXT("LastChanged");

	/**
	 * Every step the file can record, so that reading and rewriting it keeps the ones this step isn't touching.
	 * In the order a full pipeline runs them, which is the order they are written in, so the file reads as the
	 * sequence it describes rather than as whichever step happened to record itself first.
	 */
	static const TCHAR* const AllStepNames[] =
	{
		StepNames::Download,
		StepNames::Gather,
		StepNames::Import,
		StepNames::Export,
		StepNames::Compile,
		StepNames::Upload,
	};

	namespace Private
	{
		/** What the file records for one step. An empty revision was never recorded. */
		struct FStepRecord
		{
			FString LastSucceeded;
			FString LastChanged;

			bool IsEmpty() const
			{
				return LastSucceeded.IsEmpty() && LastChanged.IsEmpty();
			}
		};

		/**
		 * Read what every step recorded. Steps that recorded nothing are left absent rather than zeroed, as "never recorded"
		 * and "recorded at revision zero" would otherwise compare the same and a step could be skipped on the strength of a
		 * file that never ran it.
		 */
		static bool ReadStepRecords(const FString& InLocInfoPath, TMap<FString, FStepRecord>& OutStepRecords, FString& OutReason)
		{
			OutStepRecords.Reset();

			FString LocInfoText;
			if (!FFileHelper::LoadFileToString(LocInfoText, *InLocInfoPath))
			{
				OutReason = FPaths::FileExists(InLocInfoPath)
					? FString::Printf(TEXT("the localization info file '%s' couldn't be read"), *InLocInfoPath)
					: FString::Printf(TEXT("there's no localization info file '%s'"), *InLocInfoPath);
				return false;
			}

			TValueOrError<Json::FDocument, Json::FParseError> LocInfoDocument = Json::Parse(LocInfoText);
			TOptional<Json::FConstObject> LocInfoObject = LocInfoDocument.HasValue() ? Json::GetRootObject(LocInfoDocument.GetValue()) : TOptional<Json::FConstObject>();
			if (!LocInfoObject)
			{
				OutReason = FString::Printf(TEXT("the localization info file '%s' isn't a valid JSON object"), *InLocInfoPath);
				return false;
			}

			// Any other format version is treated as recording nothing: an older one isn't read, and a newer one may mean
			// something this reader can't know
			const TOptional<int32> LocInfoFormatVersion = Json::GetInt32Field(*LocInfoObject, FormatVersionField);
			if (!LocInfoFormatVersion || *LocInfoFormatVersion != FormatVersion)
			{
				OutReason = FString::Printf(TEXT("the localization info file '%s' isn't format version %d"), *InLocInfoPath, FormatVersion);
				return false;
			}

			const TOptional<Json::FConstObject> StepsObject = Json::GetObjectField(*LocInfoObject, StepsField);
			if (!StepsObject)
			{
				return true;
			}

			for (const TCHAR* StepName : AllStepNames)
			{
				const TOptional<Json::FConstObject> StepObject = Json::GetObjectField(*StepsObject, StepName);
				if (!StepObject)
				{
					continue;
				}

				FStepRecord StepRecord;
				if (const TOptional<FStringView> LastSucceeded = Json::GetStringField(*StepObject, LastSucceededField))
				{
					StepRecord.LastSucceeded = FString(*LastSucceeded);
				}
				if (const TOptional<FStringView> LastChanged = Json::GetStringField(*StepObject, LastChangedField))
				{
					StepRecord.LastChanged = FString(*LastChanged);
				}

				if (!StepRecord.IsEmpty())
				{
					OutStepRecords.Add(StepName, MoveTemp(StepRecord));
				}
			}

			return true;
		}

		static bool WriteStepRecords(const FString& InLocInfoPath, const TMap<FString, FStepRecord>& InStepRecords, const TSharedPtr<ILocFileNotifies>& InLocFileNotifies)
		{
			return FileUtil::WriteFileIfModified(InLocInfoPath,
				[&InStepRecords](const FString& Filename)
				{
					Json::FDocument LocInfoDocument(rapidjson::kObjectType);
					Json::FAllocator& Allocator = LocInfoDocument.GetAllocator();
					LocInfoDocument.AddMember(Json::MakeStringRef(FormatVersionField), Json::FValue(FormatVersion), Allocator);

					Json::FValue StepsValue(rapidjson::kObjectType);

					// Written in pipeline order rather than the map's, so the same records always produce the same bytes
					// and an unchanged file is left alone by WriteFileIfModified.
					for (const TCHAR* StepName : AllStepNames)
					{
						const FStepRecord* StepRecord = InStepRecords.Find(StepName);
						if (!StepRecord || StepRecord->IsEmpty())
						{
							continue;
						}

						Json::FValue StepValue(rapidjson::kObjectType);
						if (!StepRecord->LastSucceeded.IsEmpty())
						{
							StepValue.AddMember(Json::MakeStringRef(LastSucceededField), Json::MakeStringValue(StepRecord->LastSucceeded, Allocator), Allocator);
						}
						if (!StepRecord->LastChanged.IsEmpty())
						{
							StepValue.AddMember(Json::MakeStringRef(LastChangedField), Json::MakeStringValue(StepRecord->LastChanged, Allocator), Allocator);
						}
						StepsValue.AddMember(Json::MakeStringRef(StepName), MoveTemp(StepValue), Allocator);
					}

					LocInfoDocument.AddMember(Json::MakeStringRef(StepsField), MoveTemp(StepsValue), Allocator);
					return FFileHelper::SaveStringToFile(Json::WritePretty(LocInfoDocument), *Filename, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
				}, &FileUtil::TextHash, InLocFileNotifies);
		}

		static FString DescribeStepRevisions(EStepRevisions InRevisions)
		{
			if (InRevisions == (EStepRevisions::LastSucceeded | EStepRevisions::LastChanged))
			{
				return TEXT("last success and last change");
			}
			return EnumHasAnyFlags(InRevisions, EStepRevisions::LastSucceeded) ? TEXT("last success") : TEXT("last change");
		}
	}

	FString GetLocInfoPath(const FString& InDestinationPath, const FString& InManifestName)
	{
		return FPaths::ConvertRelativePathToFull(InDestinationPath) / (FPaths::GetBaseFilename(InManifestName) + TEXT(".locinfo"));
	}

	bool IsStepName(const FString& InStepName)
	{
		for (const TCHAR* StepName : AllStepNames)
		{
			if (InStepName == StepName)
			{
				return true;
			}
		}
		return false;
	}

	bool TryParseStepRevisions(const FString& InFieldNames, EStepRevisions& OutRevisions)
	{
		OutRevisions = EStepRevisions::None;

		TArray<FString> FieldNames;
		InFieldNames.ParseIntoArray(FieldNames, TEXT(","));
		for (const FString& FieldName : FieldNames)
		{
			if (FieldName == LastSucceededField)
			{
				OutRevisions |= EStepRevisions::LastSucceeded;
			}
			else if (FieldName == LastChangedField)
			{
				OutRevisions |= EStepRevisions::LastChanged;
			}
			else
			{
				return false;
			}
		}
		return OutRevisions != EStepRevisions::None;
	}

	bool RecordStepRevision(const FString& InLocInfoPath, const FString& InStepName, const FString& InRevision, EStepRevisions InRevisions, const TSharedPtr<ILocFileNotifies>& InLocFileNotifies)
	{
		if (InRevisions == EStepRevisions::None)
		{
			return true;
		}

		if (InRevision.IsEmpty())
		{
			if (!ClearStepRevisions(InLocInfoPath, InStepName, InLocFileNotifies))
			{
				UE_LOGF(LogLocalizationInfo, Error, "Failed to clear the %ls step's revisions in %ls.", *InStepName, *InLocInfoPath);
				return false;
			}

			UE_LOGF(LogLocalizationInfo, Display, "Cleared the %ls step's revisions in %ls, as it ran without a revision.", *InStepName, *InLocInfoPath);
			return true;
		}

		// Read first so the other steps survive. A file we can't make sense of contributes nothing and is replaced,
		// which is the same answer a reader would give for it.
		TMap<FString, Private::FStepRecord> StepRecords;
		FString UnusedReason;
		Private::ReadStepRecords(InLocInfoPath, StepRecords, UnusedReason);

		Private::FStepRecord& StepRecord = StepRecords.FindOrAdd(InStepName);
		if (EnumHasAnyFlags(InRevisions, EStepRevisions::LastSucceeded))
		{
			StepRecord.LastSucceeded = InRevision;
		}
		if (EnumHasAnyFlags(InRevisions, EStepRevisions::LastChanged))
		{
			StepRecord.LastChanged = InRevision;

			// A change without success is a run that failed part way, so whatever succeeded before no longer describes the
			// outputs, whichever revision either ran at
			if (!EnumHasAnyFlags(InRevisions, EStepRevisions::LastSucceeded))
			{
				StepRecord.LastSucceeded.Reset();
			}
		}

		// Reported rather than ignored: a step that quietly fails to record its revision leaves every later run
		// deciding against a revision that is not the one its output came from.
		const FString RevisionsDescription = Private::DescribeStepRevisions(InRevisions);
		if (!Private::WriteStepRecords(InLocInfoPath, StepRecords, InLocFileNotifies))
		{
			UE_LOGF(LogLocalizationInfo, Error, "Failed to record revision %ls as the %ls step's %ls in %ls.", *InRevision, *InStepName, *RevisionsDescription, *InLocInfoPath);
			return false;
		}

		UE_LOGF(LogLocalizationInfo, Display, "Recorded revision %ls as the %ls step's %ls in %ls.", *InRevision, *InStepName, *RevisionsDescription, *InLocInfoPath);
		return true;
	}

	bool ClearStepRevisions(const FString& InLocInfoPath, const FString& InStepName, const TSharedPtr<ILocFileNotifies>& InLocFileNotifies)
	{
		if (!FPaths::FileExists(InLocInfoPath))
		{
			return true;
		}

		TMap<FString, Private::FStepRecord> StepRecords;
		FString UnusedReason;
		Private::ReadStepRecords(InLocInfoPath, StepRecords, UnusedReason);

		StepRecords.Remove(InStepName);
		return Private::WriteStepRecords(InLocInfoPath, StepRecords, InLocFileNotifies);
	}

	bool ReadStepRevision(const FString& InLocInfoPath, const FString& InStepName, EStepRevisions InRevision, FString& OutRevision, FString& OutReason)
	{
		OutRevision.Reset();

		TMap<FString, Private::FStepRecord> StepRecords;
		if (!Private::ReadStepRecords(InLocInfoPath, StepRecords, OutReason))
		{
			return false;
		}

		const Private::FStepRecord* StepRecord = StepRecords.Find(InStepName);
		const FString* Revision = StepRecord
			? (InRevision == EStepRevisions::LastSucceeded ? &StepRecord->LastSucceeded : &StepRecord->LastChanged)
			: nullptr;
		if (!Revision || Revision->IsEmpty())
		{
			OutReason = FString::Printf(TEXT("the localization info file '%s' records no %s for the %s step"), *InLocInfoPath, *Private::DescribeStepRevisions(InRevision), *InStepName);
			return false;
		}

		OutRevision = *Revision;
		return true;
	}

	bool ReadGatherRevision(const FString& InLocInfoPath, FString& OutGatherRevision, FString& OutReason)
	{
		return ReadStepRevision(InLocInfoPath, StepNames::Gather, EStepRevisions::LastSucceeded, OutGatherRevision, OutReason);
	}
}
