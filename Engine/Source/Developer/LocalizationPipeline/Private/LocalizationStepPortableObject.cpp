// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationStepPortableObject.h"

#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "LocInfoFile.h"
#include "LocTextHelper.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "PortableObjectPipeline.h"
#include "ProfilingDebugging/ScopedTimers.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

// Category and structured-log id are unchanged from when this ran inside the commandlet, so existing log
// parsing and Horde issue matching keep working.
DEFINE_LOG_CATEGORY_STATIC(LogInternationalizationExportCommandlet, Log, All);
namespace InternationalizationExportCommandlet
{
	static constexpr int32 LocalizationLogIdentifier = 304;
}

namespace UE::Localization::Pipeline
{

namespace Private
{
	static FPortableObjectStepMode GetPortableObjectStepMode(const FConfigReader& Config)
	{
		FPortableObjectStepMode Mode;
		Config.GetBool(TEXT("bImportLoc"), Mode.bImport);
		Config.GetBool(TEXT("bExportLoc"), Mode.bExport);
		return Mode;
	}
}

bool FPortableObjectStep::ConfigurePhase(const FStepContext& Context)
{
	return ConfigurePhase(Context.Config);
}

bool FPortableObjectStep::ConfigurePhase(const FConfigReader& Config)
{
	Mode = Private::GetPortableObjectStepMode(Config);
	return true;
}

EStepPhase FPortableObjectStep::GetPhase() const
{
	if (Mode.bImport)
	{
		return EStepPhase::Import;
	}
	if (Mode.bExport)
	{
		return EStepPhase::Export;
	}
	return EStepPhase::Undefined;
}

bool FPortableObjectStep::Run(const FStepContext& Context)
{
	const FConfigReader& Config = Context.Config;

	// Get native culture.
	FString NativeCultureName;
	if (!Config.GetString(TEXT("NativeCulture"), NativeCultureName))
	{
		UE_LOGFMT(LogInternationalizationExportCommandlet, Error, "No native culture specified.",
			("id", InternationalizationExportCommandlet::LocalizationLogIdentifier)
		);
		return false;
	}

	// Get manifest name.
	FString ManifestName;
	if (!Config.GetString(TEXT("ManifestName"), ManifestName))
	{
		UE_LOGFMT(LogInternationalizationExportCommandlet, Error, "No manifest name specified.",
			("id", InternationalizationExportCommandlet::LocalizationLogIdentifier)
		);
		return false;
	}

	// Get archive name.
	FString ArchiveName;
	if (!Config.GetString(TEXT("ArchiveName"), ArchiveName))
	{
		UE_LOGFMT(LogInternationalizationExportCommandlet, Error, "No archive name specified.",
			("id", InternationalizationExportCommandlet::LocalizationLogIdentifier)
		);
		return false;
	}

	// Source path to the root folder that manifest/archive files live in.
	FString SourcePath;
	if (!Config.GetPath(TEXT("SourcePath"), SourcePath))
	{
		UE_LOGFMT(LogInternationalizationExportCommandlet, Error, "No source path specified.",
			("id", InternationalizationExportCommandlet::LocalizationLogIdentifier)
		);
		return false;
	}

	// Destination path that we will write files to.
	FString DestinationPath;
	if (!Config.GetPath(TEXT("DestinationPath"), DestinationPath))
	{
		UE_LOGFMT(LogInternationalizationExportCommandlet, Error, "No destination path specified.",
			("id", InternationalizationExportCommandlet::LocalizationLogIdentifier)
		);
		return false;
	}

	// Name of the file to read or write from.
	FString Filename;
	if (!Config.GetString(TEXT("PortableObjectName"), Filename))
	{
		UE_LOGFMT(LogInternationalizationExportCommandlet, Error, "No portable object name specified.",
			("id", InternationalizationExportCommandlet::LocalizationLogIdentifier)
		);
		return false;
	}

	// Get cultures to generate.
	TArray<FString> CulturesToGenerate;
	if (Config.GetStringArray(TEXT("CulturesToGenerate"), CulturesToGenerate) == 0)
	{
		UE_LOGFMT(LogInternationalizationExportCommandlet, Error, "No cultures specified for generation.",
			("id", InternationalizationExportCommandlet::LocalizationLogIdentifier)
		);
		return false;
	}

	// Get culture directory setting, default to true if not specified (used to allow picking of import directory with file open dialog from Translation Editor)
	bool bUseCultureDirectory = true;
	if (!Config.GetBool(TEXT("bUseCultureDirectory"), bUseCultureDirectory))
	{
		bUseCultureDirectory = true;
	}

	// Read in the text collapse mode to use
	ELocalizedTextCollapseMode TextCollapseMode = ELocalizedTextCollapseMode::IdenticalTextIdAndSource;
	{
		FString TextCollapseModeName;
		if (Config.GetString(TEXT("LocalizedTextCollapseMode"), TextCollapseModeName))
		{
			UEnum* LocalizedTextCollapseModeEnum = FindObjectChecked<UEnum>(nullptr, TEXT("/Script/Localization.ELocalizedTextCollapseMode"));
			const int64 TextCollapseModeInt = LocalizedTextCollapseModeEnum->GetValueByName(*TextCollapseModeName);
			if (TextCollapseModeInt != INDEX_NONE)
			{
				TextCollapseMode = (ELocalizedTextCollapseMode)TextCollapseModeInt;
			}
		}
	}

	// Read in the PO format to use
	EPortableObjectFormat POFormat = EPortableObjectFormat::Unreal;
	{
		FString POFormatName;
		if (Config.GetString(TEXT("POFormat"), POFormatName))
		{
			UEnum* POFormatEnum = FindObjectChecked<UEnum>(nullptr, TEXT("/Script/Localization.EPortableObjectFormat"));
			const int64 POFormatInt = POFormatEnum->GetValueByName(*POFormatName);
			if (POFormatInt != INDEX_NONE)
			{
				POFormat = (EPortableObjectFormat)POFormatInt;
			}
		}
	}

	namespace LocInfo = UE::Localization::LocInfo;

	// A dry run records nothing, as it changes no real file and its output is temporary. Run without a
	// revision, a step clears what it recorded instead, as its outputs may no longer match it.
	auto RecordStep = [&Context](const FString& InLocInfoPath, const TCHAR* InStepName, LocInfo::EStepRevisions InRevisions)
	{
		return Context.bIsRunningDryRun || LocInfo::RecordStepRevision(InLocInfoPath, InStepName, Context.WorkspaceRevision, InRevisions, Context.GatherManifestHelper->GetLocFileNotifies());
	};

	// Read again rather than taken from ConfigurePhase, which a commandlet run on its own never calls
	const FPortableObjectStepMode RunMode = Private::GetPortableObjectStepMode(Config);
	if (!RunMode.IsAnythingRequested())
	{
		UE_LOGFMT(LogInternationalizationExportCommandlet, Error, "Import/Export operation not detected. Use bExportLoc or bImportLoc in config section.",
			("id", InternationalizationExportCommandlet::LocalizationLogIdentifier)
		);
		return false;
	}

	if (RunMode.bImport)
	{
		UE_SCOPED_TIMER(TEXT("UInternationalizationExportCommandlet::Main Import"), LogInternationalizationExportCommandlet, Display);
		// Load the manifest and all archives
		FLocTextHelper LocTextHelper(DestinationPath, ManifestName, ArchiveName, NativeCultureName, CulturesToGenerate, Context.GatherManifestHelper->GetLocFileNotifies(), Context.GatherManifestHelper->GetPlatformSplitMode());
		LocTextHelper.SetCopyrightNotice(Context.GatherManifestHelper->GetCopyrightNotice());
		{
			FText LoadError;
			if (!LocTextHelper.LoadAll(ELocTextHelperLoadFlags::Load, &LoadError))
			{
				UE_LOGFMT(LogInternationalizationExportCommandlet, Warning, "Load error: {error}",
					("error", *LoadError.ToString()),
					("id", InternationalizationExportCommandlet::LocalizationLogIdentifier)
				);
				return true;
			}
		}

		// The manifest the archives are imported into lives at DestinationPath, so that is where the localization info
		// file goes. A failed import may already have written some archives, so it still counts as a change.
		const FString LocInfoPath = LocInfo::GetLocInfoPath(DestinationPath, ManifestName);

		// Import all PO files
		if (!PortableObjectPipeline::ImportAll(LocTextHelper, SourcePath, Filename, TextCollapseMode, POFormat, bUseCultureDirectory))
		{
			UE_LOGFMT(LogInternationalizationExportCommandlet, Error, "Failed to import localization files.",
				("id", InternationalizationExportCommandlet::LocalizationLogIdentifier)
			);
			RecordStep(LocInfoPath, LocInfo::StepNames::Import, LocInfo::EStepRevisions::LastChanged);
			return false;
		}

		// A success that cannot be recorded fails the step, as the files it wrote would no longer match what is recorded
		if (!RecordStep(LocInfoPath, LocInfo::StepNames::Import, LocInfo::EStepRevisions::LastSucceeded | LocInfo::EStepRevisions::LastChanged))
		{
			return false;
		}
	}

	if (RunMode.bExport)
	{
		UE_SCOPED_TIMER(TEXT("UInternationalizationExportCommandlet::Main (Export)"), LogInternationalizationExportCommandlet, Display);
		bool bShouldPersistComments = false;
		Config.GetBool(TEXT("ShouldPersistCommentsOnExport"), bShouldPersistComments);

		// Load the manifest and all archives
		FLocTextHelper LocTextHelper(SourcePath, ManifestName, ArchiveName, NativeCultureName, CulturesToGenerate, Context.GatherManifestHelper->GetLocFileNotifies(), Context.GatherManifestHelper->GetPlatformSplitMode());
		LocTextHelper.SetCopyrightNotice(Context.GatherManifestHelper->GetCopyrightNotice());
		{
			FText LoadError;
			if (!LocTextHelper.LoadAll(ELocTextHelperLoadFlags::Load, &LoadError))
			{
				UE_LOGFMT(LogInternationalizationExportCommandlet, Warning, "Load error: {error}",
					("error", *LoadError.ToString()),
					("id", InternationalizationExportCommandlet::LocalizationLogIdentifier)
				);
				return true;
			}
		}

		// An export reads the manifest from SourcePath, so the localization info file sits there instead
		const FString LocInfoPath = LocInfo::GetLocInfoPath(SourcePath, ManifestName);

		// Export all PO files
		if (!PortableObjectPipeline::ExportAll(LocTextHelper, DestinationPath, Filename, TextCollapseMode, POFormat, bShouldPersistComments, bUseCultureDirectory))
		{
			UE_LOGFMT(LogInternationalizationExportCommandlet, Error, "Failed to export localization files.",
				("id", InternationalizationExportCommandlet::LocalizationLogIdentifier)
			);
			RecordStep(LocInfoPath, LocInfo::StepNames::Export, LocInfo::EStepRevisions::LastChanged);
			return false;
		}

		if (!RecordStep(LocInfoPath, LocInfo::StepNames::Export, LocInfo::EStepRevisions::LastSucceeded | LocInfo::EStepRevisions::LastChanged))
		{
			return false;
		}
	}

	return true;
}

}
