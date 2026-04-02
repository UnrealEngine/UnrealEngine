// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolModes/EnumerationMode.h"
#include "Interfaces/IBuildPatchServicesModule.h"
#include "BuildPatchTool.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"

using namespace BuildPatchTool;

class FEnumerationToolMode : public IToolMode
{
public:
	FEnumerationToolMode(IBuildPatchServicesModule& InBpsInterface)
		: BpsInterface(InBpsInterface)
	{}

	virtual ~FEnumerationToolMode()
	{}

	virtual EReturnCode Execute() override
	{
		// Parse commandline
		if (ProcessCommandline() == false)
		{
			return EReturnCode::ArgumentProcessingError;
		}

		// Print help if requested
		if (bHelp)
		{
			UE_LOGF(LogBuildPatchTool, Display, "ENUMERATION MODE");
			UE_LOGF(LogBuildPatchTool, Display, "This tool supports enumerating patch data referenced by a build manifest or chunkdb.");
			UE_LOGF(LogBuildPatchTool, Display, "");
			UE_LOGF(LogBuildPatchTool, Display, "Required arguments:");
			UE_LOGF(LogBuildPatchTool, Display, "  -mode=Enumeration    Must be specified to launch the tool in enumeration mode.");
			UE_LOGF(LogBuildPatchTool, Display, "  -InputFile=\"\"        Specifies in quotes the file path to the manifest or chunkdb to enumerate from.");
			UE_LOGF(LogBuildPatchTool, Display, "  -OutputFile=\"\"       Specifies in quotes the file path to a file where the list will be saved out.");
			UE_LOGF(LogBuildPatchTool, Display, "");
			UE_LOGF(LogBuildPatchTool, Display, "Optional arguments:");
			UE_LOGF(LogBuildPatchTool, Display, "  -includesizes        When specified, the size of each file in bytes will also be output (see notes).");
			UE_LOGF(LogBuildPatchTool, Display, "");
			UE_LOGF(LogBuildPatchTool, Display, "NB: If InputFile is a manifest, the output file format will be text file with one line per file, each containing cloud relative path.");
			UE_LOGF(LogBuildPatchTool, Display, "    e.g. path/to/file");
			UE_LOGF(LogBuildPatchTool, Display, "    If InputFile is a chunk package, the output file format will be text file with one line per chunk, each containing tab separated hex chunk");
			UE_LOGF(LogBuildPatchTool, Display, "    GUID, hex chunk rolling hash, and hex chunk SHA1.");
			UE_LOGF(LogBuildPatchTool, Display, "    e.g. 2CC26D05B64363780D5CF292E6B570A3\\t078070129133079067060057\\t527490FCA1DA6FAAB0E6F6E369E372FA693CCFBB");
			UE_LOGF(LogBuildPatchTool, Display, "    Line endings are \\r\\n.");
			UE_LOGF(LogBuildPatchTool, Display, "NB: If includesizes is specified, each line of the output text file will end with a tab then the number of bytes of the file.");
			return EReturnCode::OK;
		}

		// Setup and run.
		BuildPatchServices::FPatchDataEnumerationConfiguration Settings;
		Settings.InputFile = InputFile;
		Settings.OutputFile = OutputFile;
		Settings.bIncludeSizes = bIncludeSizes;

		// Run the enumeration routine
		bool bSuccess = BpsInterface.EnumeratePatchData(Settings);
		return bSuccess ? EReturnCode::OK : EReturnCode::ToolFailure;
	}

private:

	bool ProcessCommandline()
	{
#define PARSE_SWITCH(Switch) ParseSwitch(TEXT(#Switch "="), Switch, Switches)
		TArray<FString> Tokens, Switches;
		FCommandLine::Parse(FCommandLine::Get(), Tokens, Switches);

		bHelp = ParseOption(TEXT("help"), Switches);
		if (bHelp)
		{
			return true;
		}

		// Check for deprecated ManifestFile param.
		FString ManifestFile;
		if (PARSE_SWITCH(ManifestFile))
		{
			InputFile = ManifestFile;
		}

		// Get all required parameters
		if ((!PARSE_SWITCH(InputFile) && InputFile.IsEmpty())
		  || !PARSE_SWITCH(OutputFile))
		{
			UE_LOGF(LogBuildPatchTool, Error, "InputFile and OutputFile are required parameters");
			return false;
		}
		NormalizeUriFile(InputFile);
		NormalizeUriFile(OutputFile);

		// Get optional parameters
		bIncludeSizes = ParseOption(TEXT("includesizes"), Switches);

		return true;
#undef PARSE_SWITCH
	}

private:
	IBuildPatchServicesModule& BpsInterface;
	bool bHelp;
	FString InputFile;
	FString OutputFile;
	bool bIncludeSizes;
};

BuildPatchTool::IToolModeRef BuildPatchTool::FEnumerationToolModeFactory::Create(IBuildPatchServicesModule& BpsInterface)
{
	return MakeShareable(new FEnumerationToolMode(BpsInterface));
}
