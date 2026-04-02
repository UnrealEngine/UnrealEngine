// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolModes/CompactifyMode.h"
#include "Interfaces/IBuildPatchServicesModule.h"
#include "BuildPatchTool.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "BuildPatchSettings.h"

using namespace BuildPatchTool;

class FCompactifyToolMode : public IToolMode
{
public:
	FCompactifyToolMode(IBuildPatchServicesModule& InBpsInterface)
		: BpsInterface(InBpsInterface)
	{}

	virtual ~FCompactifyToolMode()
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
			UE_LOGF(LogBuildPatchTool, Display, "COMPACTIFY MODE");
			UE_LOGF(LogBuildPatchTool, Display, "This tool supports the removal of redundant patch data from a cloud directory.");
			UE_LOGF(LogBuildPatchTool, Display, "");
			UE_LOGF(LogBuildPatchTool, Display, "Required arguments:");
			UE_LOGF(LogBuildPatchTool, Display, "  -mode=Compactify           Must be specified to launch the tool in compactify mode.");
			UE_LOGF(LogBuildPatchTool, Display, "  -CloudDir=\"\"               Specifies in quotes the cloud directory where manifest files and chunks to be compactified can be found.");
			UE_LOGF(LogBuildPatchTool, Display, "  -DataAgeThreshold=2        The minimum age in days of chunk files that will be deleted. Any unreferenced chunks older than this will be deleted.");
			UE_LOGF(LogBuildPatchTool, Display, "");
			UE_LOGF(LogBuildPatchTool, Display, "Optional arguments:");
			UE_LOGF(LogBuildPatchTool, Display, "  -preview                   Log all the actions it will take to update internal structures, but don't actually execute them.");
			UE_LOGF(LogBuildPatchTool, Display, "  -DeletedChunkLogFile=\"\"    Log the list of paths of deleted chunk files to this specified filename. All paths are relative to CloudDir.");
			UE_LOGF(LogBuildPatchTool, Display, "");
			UE_LOGF(LogBuildPatchTool, Display, "NB: If -DataAgeThreshold is not supplied, then all unreferenced existing data is eligible for deletion by the compactify process.");
			UE_LOGF(LogBuildPatchTool, Display, "");
			return EReturnCode::OK;
		}

		// Grab options
		BuildPatchServices::FCompactifyConfiguration Configuration;
		Configuration.CloudDirectory = CloudDir;
		Configuration.DataAgeThreshold = TCString<TCHAR>::Atod(*DataAgeThreshold);
		Configuration.DeletedChunkLogFile = DeletedChunkLogFile;
		Configuration.bRunPreview = bPreview;

		// Run the compactify routine
		bool bSuccess = BpsInterface.CompactifyCloudDirectory(Configuration);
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

		// Get all required parameters
		if (!(PARSE_SWITCH(CloudDir)
		   && PARSE_SWITCH(DataAgeThreshold)))
		{
			UE_LOGF(LogBuildPatchTool, Error, "CloudDir and DataAgeThreshold are required parameters");
			return false;
		}
		NormalizeUriPath(CloudDir);

		// Check required numeric values
		if (!DataAgeThreshold.IsNumeric())
		{
			UE_LOGF(LogBuildPatchTool, Error, "An error occurred processing numeric token from commandline -DataAgeThreshold=%ls", *DataAgeThreshold);
			return false;
		}

		// Get optional parameters
		PARSE_SWITCH(DeletedChunkLogFile);
		NormalizeUriFile(DeletedChunkLogFile);
		bPreview = ParseOption(TEXT("preview"), Switches);

		return true;
#undef PARSE_SWITCH
	}

private:
	IBuildPatchServicesModule& BpsInterface;
	bool bHelp;
	FString CloudDir;
	FString DataAgeThreshold;
	FString DeletedChunkLogFile;
	bool bPreview;
};

BuildPatchTool::IToolModeRef BuildPatchTool::FCompactifyToolModeFactory::Create(IBuildPatchServicesModule& BpsInterface)
{
	return MakeShareable(new FCompactifyToolMode(BpsInterface));
}
