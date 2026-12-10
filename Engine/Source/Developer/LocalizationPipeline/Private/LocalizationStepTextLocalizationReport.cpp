// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationStepTextLocalizationReport.h"

#include "Internationalization/Internationalization.h"
#include "LocTextHelper.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"
#include "ProfilingDebugging/ScopedTimers.h"

// Category and structured-log id are unchanged from when this was a commandlet in UnrealEd, so existing
// log parsing and Horde issue matching keep working.
DEFINE_LOG_CATEGORY_STATIC(LogGenerateTextLocalizationReportCommandlet, Log, All);
namespace GenerateTextLocalizationReportCommandlet
{
	static constexpr int32 LocalizationLogIdentifier = 304;
}

namespace UE::Localization::Pipeline
{

namespace Private
{
	/** Collects word counts per culture and writes, or appends to, the word count report. */
	static bool ProcessWordCountReport(const FStepContext& Context, const FString& SourcePath, const FString& DestinationPath)
	{
		// The timestamp is given by the run rather than the config, so that every target in a run can share the one the
		// run started at: a report row per target with a different time in it would not line up
		const FDateTime Timestamp = Context.Timestamp.Get(FDateTime::Now());

		FString ManifestName;
		if (!Context.Config.GetString(TEXT("ManifestName"), ManifestName))
		{
			UE_LOGFMT(LogGenerateTextLocalizationReportCommandlet, Error, "No manifest name specified.",
				("id", GenerateTextLocalizationReportCommandlet::LocalizationLogIdentifier)
			);
			return false;
		}

		FString ArchiveName;
		if (!Context.Config.GetString(TEXT("ArchiveName"), ArchiveName))
		{
			UE_LOGFMT(LogGenerateTextLocalizationReportCommandlet, Error, "No archive name specified.",
				("id", GenerateTextLocalizationReportCommandlet::LocalizationLogIdentifier)
			);
			return false;
		}

		FString WordCountReportName;
		if (!Context.Config.GetString(TEXT("WordCountReportName"), WordCountReportName))
		{
			UE_LOGFMT(LogGenerateTextLocalizationReportCommandlet, Error, "No word count report name specified.",
				("id", GenerateTextLocalizationReportCommandlet::LocalizationLogIdentifier)
			);
			return false;
		}

		TArray<FString> CulturesToGenerate;
		Context.Config.GetStringArray(TEXT("CulturesToGenerate"), CulturesToGenerate);

		for (const FString& CultureToGenerate : CulturesToGenerate)
		{
			if (!FInternationalization::Get().GetCulture(CultureToGenerate))
			{
				UE_LOGF(LogGenerateTextLocalizationReportCommandlet, Verbose, "Specified culture is not a valid runtime culture, but may be a valid base language: %ls", *CultureToGenerate);
			}
		}

		// Loaded separately from the job's helper: the report covers what is on disk for this target,
		// and takes only the file notifies and split mode from the job.
		FLocTextHelper LocTextHelper(SourcePath, ManifestName, ArchiveName, FString(), CulturesToGenerate,
			Context.GatherManifestHelper->GetLocFileNotifies(), Context.GatherManifestHelper->GetPlatformSplitMode());
		LocTextHelper.SetCopyrightNotice(Context.GatherManifestHelper->GetCopyrightNotice());

		{
			FText LoadError;
			if (!LocTextHelper.LoadAll(ELocTextHelperLoadFlags::Load, &LoadError))
			{
				UE_LOGFMT(LogGenerateTextLocalizationReportCommandlet, Warning, "{error}",
					("error", LoadError.ToString()),
					("id", GenerateTextLocalizationReportCommandlet::LocalizationLogIdentifier)
				);
				return false;
			}
		}

		FText ReportSaveError;
		if (!LocTextHelper.SaveWordCountReport(Timestamp, DestinationPath / WordCountReportName, &ReportSaveError))
		{
			UE_LOGFMT(LogGenerateTextLocalizationReportCommandlet, Warning, "{error}",
				("error", ReportSaveError.ToString()),
				("id", GenerateTextLocalizationReportCommandlet::LocalizationLogIdentifier)
			);
			return false;
		}

		return true;
	}

	/** Writes the report of entries whose namespace and key match but whose source text differs. */
	static bool ProcessConflictReport(const FStepContext& Context, const FString& DestinationPath)
	{
		FString ConflictReportName;
		if (!Context.Config.GetString(TEXT("ConflictReportName"), ConflictReportName))
		{
			UE_LOGFMT(LogGenerateTextLocalizationReportCommandlet, Error, "No conflict report name specified.",
				("id", GenerateTextLocalizationReportCommandlet::LocalizationLogIdentifier)
			);
			return false;
		}

		static const FString TxtExtension = TEXT(".txt");
		static const FString CSVExtension = TEXT(".csv");

		EConflictReportFormat ConflictReportFormat = EConflictReportFormat::None;
		const FString FileExtension = FPaths::GetExtension(ConflictReportName, /*bIncludeDot*/true);
		if (FileExtension == TxtExtension)
		{
			ConflictReportFormat = EConflictReportFormat::Txt;
		}
		else if (FileExtension == CSVExtension)
		{
			ConflictReportFormat = EConflictReportFormat::CSV;
		}
		else
		{
			// Unsupported or absent extension: csv either way, but say which case it was, because an
			// unsupported extension is a config mistake and a missing one usually is not.
			ConflictReportFormat = EConflictReportFormat::CSV;

			if (!FileExtension.IsEmpty())
			{
				UE_LOGFMT(LogGenerateTextLocalizationReportCommandlet, Warning, "The conflict report filename {file} has an unsupported extension. Only .txt and .csv is supported at this time.",
					("file", ConflictReportName),
					("id", GenerateTextLocalizationReportCommandlet::LocalizationLogIdentifier)
				);
			}
			else
			{
				UE_LOGFMT(LogGenerateTextLocalizationReportCommandlet, Warning, "The conflict report filename {file} has no extension. Defaulting the report to be generated as a .csv file.",
					("file", ConflictReportName),
					("id", GenerateTextLocalizationReportCommandlet::LocalizationLogIdentifier)
				);
			}

			ConflictReportName = FPaths::SetExtension(ConflictReportName, CSVExtension);
		}

		// The job's own helper, not a freshly loaded one: conflicts are recorded into it as the gather
		// steps run, so a separate load would have nothing to report.
		FText ReportSaveError;
		if (!Context.GatherManifestHelper->SaveConflictReport(DestinationPath / ConflictReportName, ConflictReportFormat, &ReportSaveError))
		{
			UE_LOGFMT(LogGenerateTextLocalizationReportCommandlet, Warning, "{error}",
				("error", ReportSaveError.ToString()),
				("id", GenerateTextLocalizationReportCommandlet::LocalizationLogIdentifier)
			);
			return false;
		}

		return true;
	}
}

bool FTextLocalizationReportStep::Run(const FStepContext& Context)
{
	UE_SCOPED_TIMER(TEXT("UGenerateTextLocalizationReportCommandlet::Main"), LogGenerateTextLocalizationReportCommandlet, Display);

	FString SourcePath;
	if (!Context.Config.GetPath(TEXT("SourcePath"), SourcePath))
	{
		UE_LOGFMT(LogGenerateTextLocalizationReportCommandlet, Error, "No source path specified.",
			("id", GenerateTextLocalizationReportCommandlet::LocalizationLogIdentifier)
		);
		return false;
	}

	FString DestinationPath;
	if (!Context.Config.GetPath(TEXT("DestinationPath"), DestinationPath))
	{
		UE_LOGFMT(LogGenerateTextLocalizationReportCommandlet, Error, "No destination path specified.",
			("id", GenerateTextLocalizationReportCommandlet::LocalizationLogIdentifier)
		);
		return false;
	}

	bool bWordCountReport = false;
	Context.Config.GetBool(TEXT("bWordCountReport"), bWordCountReport);

	bool bConflictReport = false;
	Context.Config.GetBool(TEXT("bConflictReport"), bConflictReport);

	// A report that fails to write is a warning rather than a failure, as it always has been: the
	// reports are reporting, and losing one is not worth failing a localization run over.
	if (bWordCountReport && !Private::ProcessWordCountReport(Context, SourcePath, DestinationPath))
	{
		UE_LOGFMT(LogGenerateTextLocalizationReportCommandlet, Warning, "Failed to generate word count report.",
			("id", GenerateTextLocalizationReportCommandlet::LocalizationLogIdentifier)
		);
	}

	if (bConflictReport && !Context.bHasGatheredText)
	{
		UE_LOGFMT(LogGenerateTextLocalizationReportCommandlet, Display,
			"Not updating the conflict report: this run did not gather the target, so it has no conflicts to report.",
			("id", GenerateTextLocalizationReportCommandlet::LocalizationLogIdentifier)
		);
	}
	else if (bConflictReport && !Private::ProcessConflictReport(Context, DestinationPath))
	{
		UE_LOGFMT(LogGenerateTextLocalizationReportCommandlet, Warning, "Failed to generate localization conflict report.",
			("id", GenerateTextLocalizationReportCommandlet::LocalizationLogIdentifier)
		);
	}

	return true;
}

}
