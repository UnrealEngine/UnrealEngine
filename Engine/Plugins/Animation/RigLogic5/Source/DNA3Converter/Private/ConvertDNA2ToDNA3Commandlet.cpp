// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ConvertDNA2ToDNA3Commandlet.h"

#include "DNA3Editor.h"
#include "DNA3ProjectConversion.h"

#include "Misc/FileHelper.h"
#include "Misc/Parse.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ConvertDNA2ToDNA3Commandlet)

namespace UE::DNA3Converter::Private
{
	void LogHelp()
	{
		UE_LOGF(LogDNA3Editor, Display, "ConvertDNA2ToDNA3: converts every legacy DNA asset to a DNA3 asset <name>_DNA3 beside it, saves it, then attaches it to each skeletal mesh naming the legacy asset.");
		UE_LOGF(LogDNA3Editor, Display, "  UnrealEditor-Cmd.exe <Project>.uproject -run=ConvertDNA2ToDNA3 [arguments]");
		UE_LOGF(LogDNA3Editor, Display, "  -PathFilter=/Game/A+/Game/B  the content paths searched, recursively (default /Game)");
		UE_LOGF(LogDNA3Editor, Display, "  -DryRun                      every check and the conversion in memory; no package made, saved or checked out");
		UE_LOGF(LogDNA3Editor, Display, "  -NoSCC                       no revision control: a read-only file is refused, nothing is made writable");
		UE_LOGF(LogDNA3Editor, Display, "  -AllMeshes                   loads every skeletal mesh too, to convert a legacy DNA a mesh embeds into <mesh>_DNA3");
		UE_LOGF(LogDNA3Editor, Display, "  -KeepLegacyUserData          leaves the legacy DNA user data on each mesh beside the DNA3 one (default: removed)");
		UE_LOGF(LogDNA3Editor, Display, "  -Reconvert                   converts again over a conversion made by another DNA3Tools revision (default: kept)");
		UE_LOGF(LogDNA3Editor, Display, "  -Report=<file.csv>           writes the report, a line a row: section, line");
		UE_LOGF(LogDNA3Editor, Display, "  -Verbose                     logs each entry of each conversion's report");
		UE_LOGF(LogDNA3Editor, Display, "  -help                        this text");
		UE_LOGF(LogDNA3Editor, Display, "Left to the user, listed under TO EDIT BY HAND: anim graphs and control rigs using the legacy RigLogic node or unit, configuration DNA3 has no place for, the legacy assets (never deleted), C++ uses.");
	}

	FString CsvField(const FString& Field)
	{
		return FString(TEXT("\"")) + Field.Replace(TEXT("\""), TEXT("\"\"")) + TEXT("\"");
	}
}

UConvertDNA2ToDNA3Commandlet::UConvertDNA2ToDNA3Commandlet()
{
	IsClient = false;
	IsServer = false;
	IsEditor = true;
	LogToConsole = true;
	ShowErrorCount = true;
}

int32 UConvertDNA2ToDNA3Commandlet::Main(const FString& Params)
{
	using namespace UE::DNA3Converter::Private;

	if (FParse::Param(*Params, TEXT("help")))
	{
		LogHelp();
		return 0;
	}
	FDNA3ProjectConversionConfig Config;
	FString PathFilter;
	if (FParse::Value(*Params, TEXT("PathFilter="), PathFilter))
	{
		PathFilter.ParseIntoArray(Config.Paths, TEXT("+"));
	}
	Config.bDryRun = FParse::Param(*Params, TEXT("DryRun"));
	Config.bNoSourceControl = FParse::Param(*Params, TEXT("NoSCC"));
	Config.bAllMeshes = FParse::Param(*Params, TEXT("AllMeshes"));
	Config.bKeepLegacyUserData = FParse::Param(*Params, TEXT("KeepLegacyUserData"));
	Config.bReconvert = FParse::Param(*Params, TEXT("Reconvert"));
	FParse::Value(*Params, TEXT("Report="), Config.ReportFile);
	Config.bVerbose = FParse::Param(*Params, TEXT("Verbose"));
	if (Config.bVerbose)
	{
		LogDNA3Editor.SetVerbosity(ELogVerbosity::Verbose);
	}

	const FDNA3ProjectConversionReport Report = UE::DNA3Converter::ConvertProject(Config);

	const TPair<const TCHAR*, const TArray<FString>*> Sections[] = {
		{TEXT("CONVERTED"), &Report.Converted},
		{TEXT("SKIPPED"), &Report.Skipped},
		{TEXT("REFUSED"), &Report.Refused},
		{TEXT("TO EDIT BY HAND"), &Report.ToEditByHand},
		{TEXT("WARNING"), &Report.Warnings}};
	TArray<FString> Csv;
	Csv.Add(TEXT("section,line"));
	for (const TPair<const TCHAR*, const TArray<FString>*>& Section : Sections)
	{
		UE_LOGF(LogDNA3Editor, Display, "%ls (%d)%ls", Section.Key, Section.Value->Num(), Config.bDryRun ? TEXT(", dry run") : TEXT(""));
		for (const FString& Line : *Section.Value)
		{
			UE_LOGF(LogDNA3Editor, Display, "  %ls", *Line);
			Csv.Add(CsvField(Section.Key) + TEXT(",") + CsvField(Line));
		}
	}
	UE_LOGF(LogDNA3Editor, Display, "ConvertDNA2ToDNA3: %d converted, %d skipped, %d refused, %d to edit by hand, %d warnings", Report.Converted.Num(), Report.Skipped.Num(), Report.Refused.Num(), Report.ToEditByHand.Num(), Report.Warnings.Num());
	if (!Config.ReportFile.IsEmpty() && !FFileHelper::SaveStringArrayToFile(Csv, *Config.ReportFile))
	{
		UE_LOGF(LogDNA3Editor, Error, "ConvertDNA2ToDNA3: the report does not write to %ls", *Config.ReportFile);
		return 1;
	}
	return Report.ExitCode();
}
