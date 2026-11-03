// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ValidatorRunExecutable.h"
#include "Logic/ProcessWrapper.h"

namespace SubmitToolParseConstants
{
	const FString UBTValidator = TEXT("UBTValidator");
}

struct FUBTTargetSelection
{
	FString EngineDir;
	FString Platform;
	FString Configuration;
	TArray<FString> TargetTypes;
	FString Arguments;
	FString PlatformArguments;
};

/**
 * One line of the UBT TargetList. A non-empty Target is written as the target name (programs and named project targets);
 * otherwise TargetType is written as -TargetType.
 */
struct FUBTTargetLine
{
	FString Target;
	FString TargetType;
	FString Platform;
	FString Configuration;
	FString Arguments;
	FString Project;
	TArray<FString> Files;
	bool bDiscoveredPlatform = false;
};

class FUBTValidator : public FValidatorRunExecutable
{

public:
	FUBTValidator(const FName& InNameId, const FSubmitToolParameters& InParameters, TSharedRef<FSubmitToolServiceProvider> InServiceProvider, const FString& InDefinition);
	virtual void ParseDefinition(const FString& InDefinition) override;
	virtual bool Validate(const FString& InCLDescription, const TArray<FSCFileRef>& InFilteredFilesInCL, const TArray<const FTag*>& InTags) override;
	virtual const FString& GetValidatorTypeName() const override { return SubmitToolParseConstants::UBTValidator; }
	virtual bool Activate() override;
	virtual void StartValidation() override;

protected:
	virtual void StopInternalValidations() override;
	virtual void ValidationFinished(const bool bHasPassed) override;

	/** Sorts InFiles into TargetList lines; files no line covers go to OutUnassignedFiles. */
	void BuildTargetLines(const TArray<FString>& InFiles, const FUBTTargetSelection& InSelection, TArray<FUBTTargetLine>& OutLines, TArray<FString>& OutUnassignedFiles);
	FString FormatTargetLine(const FUBTTargetLine& InLine, const FString& InFileListPath) const;
	/** UBT platforms for a file under Platforms/<Name>/, empty when it builds for the selected platform. */
	TArray<FString> FindPlatformsForFile(const FString& InFile, const TMap<FString, TArray<FString>>& InPlatformDirectories) const;
	TArray<FString> GetTargetTypesForSelectedPlatform(const FString& InPlatform, const FString& InHostPlatform, const FString& InConfiguration, const FString& InTarget) const;

	/** Platforms of discovered platform lines whose SDK is not known to be valid. */
	TArray<FString> GetPlatformsToCheck(const TArray<FUBTTargetLine>& InLines) const;
	/** Records the SDK status from one line of UBT -Mode=ValidatePlatforms output. */
	void ParsePlatformValidateLine(const FString& InLine);
	/** Removes discovered platform lines whose SDK is not known to be valid and reports their files. */
	void RemoveLinesWithoutSDK(TArray<FUBTTargetLine>& InOutLines);
	bool StartSDKCheck(const TArray<FString>& InPlatforms);
	void OnSDKCheckComplete(const TArray<FString>& InCheckedPlatforms, int32 InReturnCode);
	/** Drops files that no queued line compiles, so the incremental cache does not record them as validated. */
	void ExcludeUncompiledFiles(TArray<FSCFileRef>& InOutFiles) const;
	/** Writes the TargetList and queues UBT, or finishes the validation when there is nothing to build. */
	bool QueueTargetLines(const TArray<FUBTTargetLine>& InLines);
	FString GetUBTExecutablePath() const;

	TSet<FString> ExtractUprojectFiles(const TArray<FString>& InFiles);
	FString CreateFileList(const TArray<FString>& InFiles, const FString& InDirectory);
	TArray<FString> FilterFiles(const TArray<FString>& InFiles, const FString& InDirectory, const TArray<FString>& InExcludeDirectories);
	void FilterProgramFiles(const TArray<FString>& InFiles, TArray<FString>& OutNotProgramFiles, TMap<FString, TArray<FString>>& OutProgramFiles, TArray<FString>& OutUnassignedFiles);

	/** File system lookup used to find .uproject, .Build.cs and .Target.cs files, virtual so tests can fake the tree. */
	virtual TArray<FString> FindFilesInDirectory(const FString& InDirectory, const FString& InWildcard) const;

	/**
	 * Platform folder name to UBT platform names, from the DataDrivenPlatformInfo.ini files under InEngineDir. A real platform
	 * enabled for this host maps its own folder and every IniParent folder above it (e.g. a shared fake parent) to its UBT name.
	 * Not FDataDrivenPlatformInfoRegistry, which reads the running SubmitTool's own engine folder. Virtual so tests can fake it.
	 */
	virtual TMap<FString, TArray<FString>> GetDiscoveredPlatforms(const FString& InEngineDir) const;

	/**
	 * Target name per target type from the project's Intermediate/TargetInfo.json: the only target of the type, else the one
	 * marked DefaultTarget, else Default<Type>Target from the project's DefaultEngine.ini. Types with several targets and none
	 * of those are left out. Returns false when TargetInfo.json is missing or unreadable. Virtual so tests can fake it.
	 */
	virtual bool ResolveProjectTargets(const FString& InProjectFile, TMap<FString, FString>& OutTargetsByType) const;


	void PrepareUBTOptions();

protected:
	const FString ConfigurationOptions = TEXT("ConfigurationOptions");
	const FString PlatformOptions = TEXT("PlatformOptions");
	const FString StaticAnalyserOptions = TEXT("StaticAnalyserOptions");
	const FString TargetOptions = TEXT("TargetOptions");

	/** SDK status per UBT platform as reported by ValidatePlatforms. Only valid results are reused by later runs. */
	TMap<FString, bool> PlatformSDKStatus;
	TArray<FUBTTargetLine> PendingLines;
	TArray<FString> SDKCheckOutput;
	TSet<FString> UncompiledFiles;
	TUniquePtr<FProcessWrapper> SDKCheckProcess;
	bool bSDKCheckPending = false;
	bool bMissingPlatformSDKFailure = false;
};
