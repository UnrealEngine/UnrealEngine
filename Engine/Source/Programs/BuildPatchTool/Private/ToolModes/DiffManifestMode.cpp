// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolModes/DiffManifestMode.h"
#include "Interfaces/IBuildPatchServicesModule.h"
#include "BuildPatchTool.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"

using namespace BuildPatchTool;

class FDiffManifestToolMode : public IToolMode
{
public:
	FDiffManifestToolMode(IBuildPatchServicesModule& InBpsInterface)
		: BpsInterface(InBpsInterface)
	{}

	virtual ~FDiffManifestToolMode()
	{}

	virtual EReturnCode Execute() override
	{
		// Parse commandline.
		if (ProcessCommandLine() == false)
		{
			return EReturnCode::ArgumentProcessingError;
		}

		// Print help if requested.
		if (bHelp)
		{
			UE_LOGF(LogBuildPatchTool, Display, "DIFF MANIFEST MODE");
			UE_LOGF(LogBuildPatchTool, Display, "This tool mode reports the changes between two existing manifest files.");
			UE_LOGF(LogBuildPatchTool, Display, "");
			UE_LOGF(LogBuildPatchTool, Display, "Required arguments:");
			UE_LOGF(LogBuildPatchTool, Display, "  -mode=DiffManifests    Must be specified to launch the tool in diff manifests mode.");
			UE_LOGF(LogBuildPatchTool, Display, "  -ManifestA=\"\"          Specifies in quotes the file path to the base manifest.");
			UE_LOGF(LogBuildPatchTool, Display, "  -ManifestB=\"\"          Specifies in quotes the file path to the update manifest.");
			UE_LOGF(LogBuildPatchTool, Display, "");
			UE_LOGF(LogBuildPatchTool, Display, "Optional arguments:");
			UE_LOGF(LogBuildPatchTool, Display, "  -InstallTagsA=\"\"       Specifies in quotes a comma seperated list of install tags used on ManifestA. You should include empty string if you want to count untagged files.");
			UE_LOGF(LogBuildPatchTool, Display, "                           Leaving the parameter out will use all files.");
			UE_LOGF(LogBuildPatchTool, Display, "                           -InstallTagsA=\"\" will be untagged files only.");
			UE_LOGF(LogBuildPatchTool, Display, "                           -InstallTagsA=\",tag\" will be untagged files plus files tagged with 'tag'.");
			UE_LOGF(LogBuildPatchTool, Display, "                           -InstallTagsA=\"tag\" will be files tagged with 'tag' only.");
			UE_LOGF(LogBuildPatchTool, Display, "  -InstallTagsB=\"\"       Specifies in quotes a comma seperated list of install tags used on ManifestB. Same rules apply as InstallTagsA.");
			UE_LOGF(LogBuildPatchTool, Display, "  -CompareTagSet=\"\"      Specifies in quotes a comma seperated list of install tags used to calculate differential statistics betweeen the manifests. Multiple lists are allowed. Same rules apply as InstallTagsA.");
			UE_LOGF(LogBuildPatchTool, Display, "  -OutputFile=\"\"         Specifies in quotes the file path where the diff will be exported as a JSON object.");
			UE_LOGF(LogBuildPatchTool, Display, "  -PatchDescriptorPath=\"\" If specified, will write out metadata files specifying what parts of each patched file changed.");
			UE_LOGF(LogBuildPatchTool, Display, "  -OnlyPatchDescriptors    If specified with PatchDescriptorPath, DiffManifests will only emit the files and not emit diff info.");
			UE_LOGF(LogBuildPatchTool, Display, "  -RequireOptimizedDelta   If specified, fail if an optimized delta file doesn't exist.");
			UE_LOGF(LogBuildPatchTool, Display, "");
			return EReturnCode::OK;
		}

		// Calc desired tags.
		TSet<FString> TagSetA, TagSetB;
		if (bHasTagsA)
		{
			TagSetA = ProcessTagList(InstallTagsA);
		}
		if (bHasTagsB)
		{
			TagSetB = ProcessTagList(InstallTagsB);
		}

		TArray<TSet<FString>> CompareTagSets;

		for (const FString& CompareTagsList : CompareTagsArray)
		{
			CompareTagSets.Add(ProcessTagList(CompareTagsList));
		}

		// Setup and run.
		BuildPatchServices::FDiffManifestsConfiguration Configuration;
		Configuration.ManifestAUri = ManifestA;
		Configuration.ManifestBUri = ManifestB;
		Configuration.TagSetA = TagSetA;
		Configuration.TagSetB = TagSetB;
		Configuration.CompareTagSets = CompareTagSets;
		Configuration.OutputFilePath = OutputFile;
		Configuration.OutputPatchDescriptorPath = PatchDescriptorPath;
		Configuration.bOnlyPatchDescriptors = bOnlyPatchDescriptors;
		Configuration.bRequireOptimizedDelta = bRequireOptimizedDelta;
		Configuration.bEmitInstallTime = !bSkipInstallTime;

		// Run the merge manifest routine.
		bool bSuccess = BpsInterface.DiffManifests(Configuration);
		return bSuccess ? EReturnCode::OK : EReturnCode::ToolFailure;
	}

private:

	bool ProcessCommandLine()
	{
#define PARSE_SWITCH(Switch) ParseSwitch(TEXT(#Switch "="), Switch, Switches)
		TArray<FString> Tokens, Switches;
		FCommandLine::Parse(FCommandLine::Get(), Tokens, Switches);

		bHelp = ParseOption(TEXT("help"), Switches);
		if (bHelp)
		{
			return true;
		}

		// Get all required parameters.
		if (!(PARSE_SWITCH(ManifestA)
		   && PARSE_SWITCH(ManifestB)))
		{
			UE_LOGF(LogBuildPatchTool, Error, "ManifestA and ManifestB are required parameters.");
			return false;
		}
		NormalizeUriFile(ManifestA);
		NormalizeUriFile(ManifestB);

		// Get optional parameters
		bHasTagsA = PARSE_SWITCH(InstallTagsA);
		bHasTagsB = PARSE_SWITCH(InstallTagsB);
		PARSE_SWITCH(OutputFile);
		NormalizeUriFile(OutputFile);

		ParseSwitches(TEXT("CompareTagSet="), CompareTagsArray, Switches);

		PARSE_SWITCH(PatchDescriptorPath);
		NormalizeUriFile(PatchDescriptorPath);

		bRequireOptimizedDelta = ParseOption(TEXT("RequireOptimizedDelta"), Switches);
		bOnlyPatchDescriptors = ParseOption(TEXT("OnlyPatchDescriptors"), Switches);
		bSkipInstallTime = ParseOption(TEXT("SkipInstallTime"), Switches);

		return true;
#undef PARSE_SWITCH
	}

	TSet<FString> ProcessTagList(const FString& TagCommandLine) const
	{
		TArray<FString> TagArray;
		TagCommandLine.ParseIntoArray(TagArray, TEXT(","), false);
		for (FString& Tag : TagArray)
		{
			Tag.TrimStartAndEndInline();
		}
		if (TagArray.Num() == 0)
		{
			TagArray.Add(TEXT(""));
		}
		return TSet<FString>(MoveTemp(TagArray));
	}

private:
	IBuildPatchServicesModule& BpsInterface;
	bool bHelp;
	FString ManifestA;
	FString ManifestB;
	TArray<FString> CompareTagsArray;
	bool bHasTagsA;
	bool bHasTagsB;
	FString InstallTagsA;
	FString InstallTagsB;
	FString OutputFile;
	FString PatchDescriptorPath;
	bool bRequireOptimizedDelta;
	bool bOnlyPatchDescriptors;
	bool bSkipInstallTime;
};

BuildPatchTool::IToolModeRef BuildPatchTool::FDiffManifestToolModeFactory::Create(IBuildPatchServicesModule& BpsInterface)
{
	return MakeShareable(new FDiffManifestToolMode(BpsInterface));
}
