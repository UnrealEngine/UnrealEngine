// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UBTValidator.h"

#include "Algo/AllOf.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProperties.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/StringOutputDevice.h"
#include "Serialization/JsonSerializer.h"

#include "CommandLine/CmdLineParameters.h"

#include "Configuration/Configuration.h"
#include "Logic/Validators/ValidatorFactory.h"
#include "Logging/SubmitToolLog.h"
#include "Models/ModelInterface.h"
#include "Models/SubmitToolUserPrefs.h"

REGISTER_VALIDATOR_TYPE(SubmitToolParseConstants::UBTValidator, FUBTValidator)

namespace UBTValidatorPrivate
{
	/**
	 * InArguments without the switch InArgument. Arguments are split at whitespace outside double quotes, as the command line is,
	 * and compared without their quotes and case-insensitively, as UBT does. Kept arguments are copied verbatim, quotes included.
	 */
	static FString RemoveArgument(const FString& InArguments, const TCHAR* InArgument)
	{
		FString Result;
		const int32 Length = InArguments.Len();
		int32 Index = 0;
		while (Index < Length)
		{
			if (FChar::IsWhitespace(InArguments[Index]))
			{
				++Index;
				continue;
			}

			const int32 Start = Index;
			bool bInQuotes = false;
			while (Index < Length && (bInQuotes || !FChar::IsWhitespace(InArguments[Index])))
			{
				if (InArguments[Index] == TCHAR('"'))
				{
					bInQuotes = !bInQuotes;
				}
				++Index;
			}

			const FString Argument = InArguments.Mid(Start, Index - Start);
			if (!Argument.Replace(TEXT("\""), TEXT("")).Equals(InArgument, ESearchCase::IgnoreCase))
			{
				if (!Result.IsEmpty())
				{
					Result += TCHAR(' ');
				}
				Result += Argument;
			}
		}
		return Result;
	}
}

FUBTValidator::FUBTValidator(const FName& InNameId, const FSubmitToolParameters& InParameters, TSharedRef<FSubmitToolServiceProvider> InServiceProvider, const FString& InDefinition) :
	FValidatorRunExecutable(InNameId, InParameters, InServiceProvider, InDefinition)
{
	ParseDefinition(InDefinition);
}
void FUBTValidator::ParseDefinition(const FString& InDefinition)
{
	FStringOutputDevice Errors;
	Definition = MakeUnique<FUBTValidatorDefinition>();
	FUBTValidatorDefinition* ModifyableDefinition = const_cast<FUBTValidatorDefinition*>(GetTypedDefinition<FUBTValidatorDefinition>());
	FUBTValidatorDefinition::StaticStruct()->ImportText(*InDefinition, ModifyableDefinition, nullptr, 0, &Errors, FUBTValidatorDefinition::StaticStruct()->GetName());

	if(!Errors.IsEmpty())
	{
		UE_LOGF(LogSubmitTool, Error, "[%ls] Error loading parameter file %ls", *GetValidatorName(), *Errors);
		FModelInterface::SetErrorState();
	}
}

bool FUBTValidator::Validate(const FString& InCLDescription, const TArray<FSCFileRef>& InFilteredFilesInCL, const TArray<const FTag*>& InTags)
{
	const FUBTValidatorDefinition* TypedDefinition = GetTypedDefinition<FUBTValidatorDefinition>();

	// get the list of files to validate
	TArray<FString> Files;

	for(const FSCFileRef& File : InFilteredFilesInCL)
	{
		Files.Add(File->GetFilename());
	}

	FString Platform = TypedDefinition->Platform;
	if(TypedDefinition->Platforms.Num() != 0)
	{
		FString SelectedOption = OptionsProvider.GetSelectedOptionKey(PlatformOptions);
		if(!TypedDefinition->Platforms.Contains(SelectedOption))
		{
			UE_LOGF(LogValidators, Error, "[%ls] Selected option %ls is not contained in the Platforms:\n%ls", *GetValidatorName(), *SelectedOption, *FString::Join(TypedDefinition->Platforms, TEXT("\n")));
			return false;
		}

		Platform = SelectedOption;
	}

	FString Configuration = TypedDefinition->Configuration;
	if(TypedDefinition->Configurations.Num() != 0)
	{
		FString SelectedOption = OptionsProvider.GetSelectedOptionKey(ConfigurationOptions);
		if(!TypedDefinition->Configurations.Contains(SelectedOption))
		{
			UE_LOGF(LogValidators, Error, "[%ls] Selected option %ls is not contained in the Configurations:\n%ls", *GetValidatorName(), *SelectedOption, *FString::Join(TypedDefinition->Configurations, TEXT("\n")));
			return false;
		}

		Configuration = SelectedOption;
	}

	FString Target = TypedDefinition->Target;
	if(!TypedDefinition->bBuildAllTargetTypes && TypedDefinition->Targets.Num() != 0)
	{
		FString SelectedOption = OptionsProvider.GetSelectedOptionKey(TargetOptions);
		if(!TypedDefinition->Targets.Contains(SelectedOption))
		{
			UE_LOGF(LogValidators, Error, "[%ls] Selected option %ls is not contained in the Targets:\n%ls", *GetValidatorName(), *SelectedOption, *FString::Join(TypedDefinition->Targets, TEXT("\n")));
			return false;
		}

		Target = SelectedOption;
	}

	const FString HostPlatform = FPlatformMisc::GetUBTPlatform();

	FUBTTargetSelection Selection;
	Selection.EngineDir = FPaths::Combine(FConfiguration::Substitute(TEXT("$(root)")), TEXT("Engine"));
	Selection.Platform = Platform;
	Selection.Configuration = Configuration;
	Selection.TargetTypes = GetTargetTypesForSelectedPlatform(Platform, HostPlatform, Configuration, Target);
	Selection.Arguments = TypedDefinition->ExecutableArguments;
	Selection.PlatformArguments = TypedDefinition->ExecutableArguments;
	if(TypedDefinition->bUseStaticAnalyser)
	{
		FString StaticAnalyzser = TypedDefinition->StaticAnalyser;
		if(TypedDefinition->StaticAnalysers.Num() > 0)
		{
			FString SelectedOption = OptionsProvider.GetSelectedOptionKey(StaticAnalyserOptions);
			if(!TypedDefinition->StaticAnalysers.Contains(SelectedOption))
			{
				UE_LOGF(LogValidators, Error, "[%ls] Selected option %ls is not contained in the StaticAnalysers:\n%ls", *GetValidatorName(), *SelectedOption, *FString::Join(TypedDefinition->StaticAnalysers, TEXT("\n")));
				return false;
			}

			StaticAnalyzser = SelectedOption;
		}

		Selection.Arguments = FString::Printf(TEXT("%s %s%s"), *TypedDefinition->ExecutableArguments, *TypedDefinition->StaticAnalyserArg, *StaticAnalyzser);
		// Discovered platform lines get the platform's default analyser, the selected platform keeps the user's choice
		Selection.PlatformArguments = FString::Printf(TEXT("%s %sDefault"), *TypedDefinition->ExecutableArguments, *TypedDefinition->StaticAnalyserArg);
	}

	TArray<FUBTTargetLine> Lines;
	TArray<FString> UnassignedFiles;
	BuildTargetLines(Files, Selection, Lines, UnassignedFiles);

	if(!UnassignedFiles.IsEmpty())
	{
		UE_LOGF(LogValidators, Warning, "[%ls] These files are not compiled by any target:\n%ls", *GetValidatorName(), *FString::Join(UnassignedFiles, TEXT("\n")));
	}

	// Shown in the validator's output, not only the log, and never an error: the files cannot be compiled here
	for(const FString& Warning : UnsupportedProgramWarnings)
	{
		LogFailure(Warning, true);
	}

	bMissingPlatformSDKFailure = false;
	UncompiledFiles = TSet<FString>(UnassignedFiles);
	UncompiledFiles.Append(UnsupportedProgramFiles);
	PendingLines = MoveTemp(Lines);

	const TArray<FString> PlatformsToCheck = GetPlatformsToCheck(PendingLines);
	if(!PlatformsToCheck.IsEmpty())
	{
		return StartSDKCheck(PlatformsToCheck);
	}

	RemoveLinesWithoutSDK(PendingLines);
	return QueueTargetLines(PendingLines);
}

void FUBTValidator::StartValidation()
{
	// Before the base sets Running: a check from an earlier run keeps going when the task leaves Running without
	// StopInternalValidations (e.g. a tag skip)
	bSDKCheckPending = false;
	if(SDKCheckProcess.IsValid())
	{
		SDKCheckProcess->Stop();
	}

	FValidatorRunExecutable::StartValidation();
}

void FUBTValidator::StopInternalValidations()
{
	bSDKCheckPending = false;
	if(SDKCheckProcess.IsValid())
	{
		SDKCheckProcess->Stop();
	}
	PendingLines.Reset();

	FValidatorRunExecutable::StopInternalValidations();
}

void FUBTValidator::ValidationFinished(const bool bHasPassed)
{
	ExcludeUncompiledFiles(FilteredFiles);
	if(bHasPassed && bMissingPlatformSDKFailure)
	{
		FailureReason = EFailureReason::Errors;
	}
	FValidatorRunExecutable::ValidationFinished(bHasPassed && !bMissingPlatformSDKFailure);
}

void FUBTValidator::ExcludeUncompiledFiles(TArray<FSCFileRef>& InOutFiles) const
{
	InOutFiles.RemoveAll([this](const FSCFileRef& File)
	{
		return UncompiledFiles.Contains(File->GetFilename());
	});
}

TArray<FString> FUBTValidator::GetTargetTypesForSelectedPlatform(const FString& InPlatform, const FString& InHostPlatform, const FString& InConfiguration, const FString& InTarget) const
{
	const FUBTValidatorDefinition* TypedDefinition = GetTypedDefinition<FUBTValidatorDefinition>();
	if(!TypedDefinition->bBuildAllTargetTypes)
	{
		return { InTarget };
	}

	if(!InPlatform.Equals(InHostPlatform, ESearchCase::IgnoreCase))
	{
		// Same target type as the discovered platform lines
		return { TypedDefinition->PlatformTargetType };
	}

	// UBT's default supported configurations for editor targets (TargetRules.GetSupportedConfigurations)
	const bool bEditorConfiguration = InConfiguration.Equals(TEXT("Debug"), ESearchCase::IgnoreCase)
		|| InConfiguration.Equals(TEXT("DebugGame"), ESearchCase::IgnoreCase)
		|| InConfiguration.Equals(TEXT("Development"), ESearchCase::IgnoreCase);
	return bEditorConfiguration ? TArray<FString>{ TEXT("Editor"), TEXT("Client"), TEXT("Server") } : TArray<FString>{ TEXT("Client"), TEXT("Server") };
}

TArray<FString> FUBTValidator::GetPlatformsToCheck(const TArray<FUBTTargetLine>& InLines) const
{
	TArray<FString> Platforms;
	for(const FUBTTargetLine& Line : InLines)
	{
		if(Line.bDiscoveredPlatform && !PlatformSDKStatus.FindRef(Line.Platform))
		{
			Platforms.AddUnique(Line.Platform);
		}
	}
	return Platforms;
}

void FUBTValidator::ParsePlatformValidateLine(const FString& InLine)
{
	static const FString Marker = TEXT("##PlatformValidate:");

	const int32 MarkerIndex = InLine.Find(Marker, ESearchCase::CaseSensitive);
	if(MarkerIndex == INDEX_NONE)
	{
		return;
	}

	// "##PlatformValidate: <Platform> VALID|INVALID [sdk version]"
	TArray<FString> Tokens;
	InLine.Mid(MarkerIndex + Marker.Len()).ParseIntoArrayWS(Tokens);
	if(Tokens.Num() >= 2)
	{
		PlatformSDKStatus.Add(Tokens[0], Tokens[1].Equals(TEXT("VALID"), ESearchCase::IgnoreCase));
	}
}

void FUBTValidator::RemoveLinesWithoutSDK(TArray<FUBTTargetLine>& InOutLines)
{
	const FUBTValidatorDefinition* TypedDefinition = GetTypedDefinition<FUBTValidatorDefinition>();

	TMap<FString, TSet<FString>> SkippedFilesByPlatform;
	InOutLines.RemoveAll([&SkippedFilesByPlatform, this](const FUBTTargetLine& Line)
	{
		if(!Line.bDiscoveredPlatform || PlatformSDKStatus.FindRef(Line.Platform))
		{
			return false;
		}

		SkippedFilesByPlatform.FindOrAdd(Line.Platform).Append(Line.Files);
		return true;
	});

	for(const TPair<FString, TSet<FString>>& SkippedFiles : SkippedFilesByPlatform)
	{
		// Includes files another line compiles, they still need this platform once its SDK is valid
		UncompiledFiles.Append(SkippedFiles.Value);

		const FString Reason = PlatformSDKStatus.Contains(SkippedFiles.Key)
			? FString::Printf(TEXT("the %s SDK is not valid on this machine (set up the SDK or AutoSDK, or rely on a preflight)"), *SkippedFiles.Key)
			: FString::Printf(TEXT("the %s SDK could not be checked (see the ValidatePlatforms output above)"), *SkippedFiles.Key);
		LogFailure(FString::Printf(TEXT("[%s] %s files are not compiled because %s:\n%s"),
			*GetValidatorName(), *SkippedFiles.Key, *Reason, *FString::Join(SkippedFiles.Value, TEXT("\n"))), !TypedDefinition->bFailOnMissingPlatformSDK);
	}

	if(TypedDefinition->bFailOnMissingPlatformSDK && !SkippedFilesByPlatform.IsEmpty())
	{
		bMissingPlatformSDKFailure = true;
	}
}

bool FUBTValidator::StartSDKCheck(const TArray<FString>& InPlatforms)
{
	const FUBTValidatorDefinition* TypedDefinition = GetTypedDefinition<FUBTValidatorDefinition>();
	const FString ExecutablePath = GetUBTExecutablePath();
	const FString Arguments = FString::Printf(TEXT("-Mode=ValidatePlatforms -Platforms=%s"), *FString::Join(InPlatforms, TEXT("+")));
	UE_LOGF(LogValidators, Log, "[%ls] Checking platform SDKs: %ls %ls", *GetValidatorName(), *ExecutablePath, *Arguments);

	// Not in Processes: the base class finishes the validation once every entry there completes
	// Drops results from earlier runs, so a failed check is reported as unchecked rather than as a stale INVALID
	for(const FString& Platform : InPlatforms)
	{
		PlatformSDKStatus.Remove(Platform);
	}

	bSDKCheckPending = true;
	SDKCheckOutput.Reset();
	SDKCheckProcess = MakeUnique<FProcessWrapper>(TEXT("ValidatePlatforms"), ExecutablePath, Arguments,
		FOnCompleted::CreateLambda([this, InPlatforms](const int32 InReturnCode)
		{
			OnSDKCheckComplete(InPlatforms, InReturnCode);
		}),
		FOnOutputLine::CreateLambda([this](const FString InOutput, const EProcessOutputType& InType)
		{
			ParsePlatformValidateLine(InOutput);
			SDKCheckOutput.Add(InOutput);
		}),
		FConfiguration::Substitute(TEXT("$(root)")), TypedDefinition->bLaunchHidden, TypedDefinition->bLaunchReallyHidden);

	if(!SDKCheckProcess->Start())
	{
		// Start() runs OnCompleted for some failures and not others, OnSDKCheckComplete only acts once
		OnSDKCheckComplete(InPlatforms, SDKCheckProcess->ExitCode);
	}
	return true;
}

void FUBTValidator::OnSDKCheckComplete(const TArray<FString>& InCheckedPlatforms, int32 InReturnCode)
{
	if(!bSDKCheckPending)
	{
		return;
	}
	bSDKCheckPending = false;

	if(!GetIsRunning())
	{
		return;
	}

	// A failed check (e.g. another UBT holding the mutex) records nothing, so it runs again next time
	const bool bAllReported = Algo::AllOf(InCheckedPlatforms, [this](const FString& Platform) { return PlatformSDKStatus.Contains(Platform); });
	if(InReturnCode != 0 || !bAllReported)
	{
		UE_LOGF(LogValidators, Warning, "[%ls] The platform SDK check exited with code %d. Output:\n%ls", *GetValidatorName(), InReturnCode, *FString::Join(SDKCheckOutput, TEXT("\n")));
	}

	RemoveLinesWithoutSDK(PendingLines);
	if(!QueueTargetLines(PendingLines))
	{
		FailureReason = EFailureReason::UnspecifiedFailure;
		ValidationFinished(false);
	}
}

bool FUBTValidator::QueueTargetLines(const TArray<FUBTTargetLine>& InLines)
{
	if(InLines.IsEmpty())
	{
		UE_LOGF(LogValidators, Log, "[%ls] No target to build", *GetValidatorName());
		ValidationFinished(true);
		return true;
	}

	const FUBTValidatorDefinition* TypedDefinition = GetTypedDefinition<FUBTValidatorDefinition>();
	const FString SubmitToolIntermediateDir = FPaths::EngineIntermediateDir();

	TArray<FString> Targets;
	for(const FUBTTargetLine& Line : InLines)
	{
		const FString FileListPath = CreateFileList(Line.Files, SubmitToolIntermediateDir + TEXT("SubmitTool/FileLists/"));
		FString TargetStr = FormatTargetLine(Line, FileListPath);
		UE_LOGF(LogValidators, Log, "[%ls] Using Target: %ls", *GetValidatorName(), *TargetStr);
		Targets.Add(MoveTemp(TargetStr));
	}

	const FString TargetListPath = CreateFileList(Targets, SubmitToolIntermediateDir + TEXT("SubmitTool/TargetLists/"));
	const FString FinalArgs = FString::Printf(TEXT("%s\"%s\""), *TypedDefinition->TargetListArgument, *TargetListPath);

	const FString AbsoluteExecutablePath = GetUBTExecutablePath();
	return QueueProcess(GetProcessName(AbsoluteExecutablePath), AbsoluteExecutablePath, FinalArgs);
}

FString FUBTValidator::GetUBTExecutablePath() const
{
	const FUBTValidatorDefinition* TypedDefinition = GetTypedDefinition<FUBTValidatorDefinition>();

	FString ExecutablePath = TypedDefinition->ExecutablePath;
	if(TypedDefinition->ExecutableCandidates.Num() != 0)
	{
		ExecutablePath = OptionsProvider.GetSelectedOptionValue(ExecutableOptions);
	}

	return FConfiguration::SubstituteAndNormalizeFilename(ExecutablePath);
}

bool FUBTValidator::Activate()
{
	bIsValidSetup = FValidatorRunExecutable::Activate();

	const FUBTValidatorDefinition* TypedDefinition = GetTypedDefinition<FUBTValidatorDefinition>();

	PrepareUBTOptions();
	PrepareExecutableOptions();

	bIsValidSetup = bIsValidSetup && !TypedDefinition->ProjectArgument.IsEmpty();

	bIsValidSetup = bIsValidSetup && !TypedDefinition->Configuration.IsEmpty();
	bIsValidSetup = bIsValidSetup && !TypedDefinition->Platform.IsEmpty();
	bIsValidSetup = bIsValidSetup && (!TypedDefinition->Target.IsEmpty() || TypedDefinition->Targets.Num() > 0 || TypedDefinition->bBuildAllTargetTypes);

	if(TypedDefinition->bUseStaticAnalyser)
	{
		bIsValidSetup = bIsValidSetup && !TypedDefinition->StaticAnalyserArg.IsEmpty();
		bIsValidSetup = bIsValidSetup && (!TypedDefinition->StaticAnalyser.IsEmpty() || TypedDefinition->StaticAnalysers.Num() > 0);
	}

	return bIsValidSetup;
}

void FUBTValidator::BuildTargetLines(const TArray<FString>& InFiles, const FUBTTargetSelection& InSelection, TArray<FUBTTargetLine>& OutLines, TArray<FString>& OutUnassignedFiles)
{
	const FUBTValidatorDefinition* TypedDefinition = GetTypedDefinition<FUBTValidatorDefinition>();

	UnsupportedProgramFiles.Reset();
	UnsupportedProgramWarnings.Reset();

	TArray<FString> NotProgramFiles;
	TMap<FString, TArray<FString>> ProgramFiles;
	TMap<FString, FString> ProgramTargetFiles;
	FilterProgramFiles(InFiles, NotProgramFiles, ProgramFiles, ProgramTargetFiles, OutUnassignedFiles);

	for(const TPair<FString, TArray<FString>>& ProgramFileList : ProgramFiles)
	{
		// UBT rejects the whole TargetList for a target that does not support the platform, so leave those programs out
		TArray<FString> SupportedPlatforms;
		const FString* TargetFile = ProgramTargetFiles.Find(ProgramFileList.Key);
		if(TargetFile != nullptr && GetProgramSupportedPlatforms(ProgramFileList.Key, *TargetFile, SupportedPlatforms) && !SupportedPlatforms.Contains(InSelection.Platform))
		{
			UnsupportedProgramWarnings.Add(FString::Printf(TEXT("[%s] Program %s only supports %s, so these files are not compiled for %s. Validate them on a supported platform:\n%s"),
				*GetValidatorName(), *ProgramFileList.Key, *FString::Join(SupportedPlatforms, TEXT(", ")), *InSelection.Platform, *FString::Join(ProgramFileList.Value, TEXT("\n"))));
			UnsupportedProgramFiles.Append(ProgramFileList.Value);
			continue;
		}

		FUBTTargetLine& Line = OutLines.AddDefaulted_GetRef();
		Line.Target = ProgramFileList.Key;
		Line.Platform = InSelection.Platform;
		Line.Configuration = InSelection.Configuration;
		// A program's files are in its own modules, which UBT builds anyway. -AllModules would add every engine module, and a
		// program built without Engine (bCompileAgainstEngine = false) then fails in UHT on the Engine headers.
		Line.Arguments = UBTValidatorPrivate::RemoveArgument(InSelection.Arguments, TEXT("-AllModules"));
		Line.Files = ProgramFileList.Value;

		TSet<FString> ProgramProjectFiles = ExtractUprojectFiles(ProgramFileList.Value);
		if(ProgramProjectFiles.Num() > 0)
		{
			if(ProgramProjectFiles.Num() > 1)
			{
				UE_LOGF(LogSubmitTool, Warning, "More than one uprojects found for Program %ls, using the first one of:\n%ls", *ProgramFileList.Key, *FString::Join(ProgramProjectFiles, TEXT("\n")));
			}

			Line.Project = *(ProgramProjectFiles.CreateIterator());
		}
	}

	TMap<FString, TArray<FString>> PlatformDirectories;
	if(TypedDefinition->bDiscoverPlatforms)
	{
		for(const TPair<FString, TArray<FString>>& Discovered : GetDiscoveredPlatforms(InSelection.EngineDir))
		{
			// A folder the selected platform builds from (e.g. Windows, also parent of WinGDK) stays on the selected lines
			if(Discovered.Value.Contains(InSelection.Platform))
			{
				continue;
			}

			TArray<FString> Platforms = Discovered.Value.FilterByPredicate([TypedDefinition](const FString& Platform)
			{
				return !TypedDefinition->ExcludedPlatforms.Contains(Platform);
			});
			if(!Platforms.IsEmpty())
			{
				PlatformDirectories.Add(Discovered.Key, MoveTemp(Platforms));
			}
		}
	}

	// Empty key holds the files built for the selected platform. Platform folder files stay there too, since platform folders
	// also hold host modules (e.g. Platforms/<Console>/Source/Developer); UBT skips the files a target does not contain.
	TMap<FString, TArray<FString>> FilesByPlatform;
	for(const FString& File : NotProgramFiles)
	{
		FilesByPlatform.FindOrAdd(FString()).Add(File);
		for(const FString& Platform : FindPlatformsForFile(File, PlatformDirectories))
		{
			FilesByPlatform.FindOrAdd(Platform).Add(File);
		}
	}

	// Across all platforms, a file is covered when any line compiles it
	TSet<FString> AssignedFiles;
	for(const TPair<FString, TArray<FString>>& PlatformFiles : FilesByPlatform)
	{
		const bool bIsSelectedPlatform = PlatformFiles.Key.IsEmpty();
		const FString& Platform = bIsSelectedPlatform ? InSelection.Platform : PlatformFiles.Key;
		const FString& Arguments = bIsSelectedPlatform ? InSelection.Arguments : InSelection.PlatformArguments;
		const TArray<FString> TargetTypes = bIsSelectedPlatform ? InSelection.TargetTypes : TArray<FString>{ TypedDefinition->PlatformTargetType };

		// bUseNamedTargets: only types in InTargetNames get a line, named; otherwise every type gets a -TargetType line
		auto AddLines = [&OutLines, &AssignedFiles, &InSelection, &Platform, &Arguments, bIsSelectedPlatform](const TArray<FString>& InLineFiles, const FString& InProject, const TArray<FString>& InTargetTypes, bool bUseNamedTargets, const TMap<FString, FString>& InTargetNames)
		{
			bool bAddedLine = false;
			for(const FString& TargetType : InTargetTypes)
			{
				const FString* TargetName = bUseNamedTargets ? InTargetNames.Find(TargetType) : nullptr;
				if(InLineFiles.IsEmpty() || (bUseNamedTargets && TargetName == nullptr))
				{
					continue;
				}

				FUBTTargetLine& Line = OutLines.AddDefaulted_GetRef();
				Line.Target = TargetName != nullptr ? *TargetName : FString();
				Line.TargetType = TargetType;
				Line.Platform = Platform;
				Line.Configuration = InSelection.Configuration;
				Line.Arguments = Arguments;
				Line.Project = InProject;
				Line.Files = InLineFiles;
				Line.bDiscoveredPlatform = !bIsSelectedPlatform;
				bAddedLine = true;
			}

			if(bAddedLine)
			{
				AssignedFiles.Append(InLineFiles);
			}
		};

		TArray<FString> ProjectDirs;
		for(const FString& ProjectFile : ExtractUprojectFiles(PlatformFiles.Value))
		{
			const FString ProjectDir = FPaths::GetPath(ProjectFile);
			ProjectDirs.Add(ProjectDir);
			const TArray<FString> ProjectFiles = FilterFiles(PlatformFiles.Value, ProjectDir, TArray<FString>());

			if(!TypedDefinition->bBuildAllTargetTypes && bIsSelectedPlatform)
			{
				AddLines(ProjectFiles, ProjectFile, TargetTypes, false, TMap<FString, FString>());
				continue;
			}

			// Named targets: -TargetType falls back to the engine's target when the project has none of the type, and fails
			// the whole run when the project has several and no default
			TMap<FString, FString> ProjectTargets;
			if(ResolveProjectTargets(ProjectFile, ProjectTargets))
			{
				AddLines(ProjectFiles, ProjectFile, TargetTypes, true, ProjectTargets);
			}
			else if(bIsSelectedPlatform && TargetTypes.Contains(TEXT("Editor")))
			{
				AddLines(ProjectFiles, ProjectFile, { TEXT("Editor") }, false, TMap<FString, FString>());
			}
		}

		AddLines(FilterFiles(PlatformFiles.Value, InSelection.EngineDir, ProjectDirs), FString(), TargetTypes, false, TMap<FString, FString>());
	}

	for(const FString& File : NotProgramFiles)
	{
		FString NormalizedFile = File;
		FPaths::NormalizeFilename(NormalizedFile);
		if(!AssignedFiles.Contains(NormalizedFile))
		{
			OutUnassignedFiles.Add(File);
		}
	}
}

FString FUBTValidator::FormatTargetLine(const FUBTTargetLine& InLine, const FString& InFileListPath) const
{
	const FUBTValidatorDefinition* TypedDefinition = GetTypedDefinition<FUBTValidatorDefinition>();

	FString TargetStr = InLine.Target.IsEmpty()
		? FString::Printf(TEXT("%s %s -TargetType=%s %s"), *InLine.Platform, *InLine.Configuration, *InLine.TargetType, *InLine.Arguments)
		: FString::Printf(TEXT("%s %s %s %s"), *InLine.Target, *InLine.Platform, *InLine.Configuration, *InLine.Arguments);

	if(!InLine.Project.IsEmpty())
	{
		TargetStr += FString::Printf(TEXT(" %s\"%s\""), *TypedDefinition->ProjectArgument, *InLine.Project);
	}

	TargetStr += FString::Printf(TEXT(" %s\"%s\""), *TypedDefinition->FileListArgument, *InFileListPath);
	return TargetStr;
}

TArray<FString> FUBTValidator::FindPlatformsForFile(const FString& InFile, const TMap<FString, TArray<FString>>& InPlatformDirectories) const
{
	static const FString PlatformsSegment = TEXT("/Platforms/");

	const int32 SegmentIndex = InFile.Find(PlatformsSegment, ESearchCase::IgnoreCase);
	if(InPlatformDirectories.IsEmpty() || SegmentIndex == INDEX_NONE)
	{
		return {};
	}

	const int32 DirectoryStart = SegmentIndex + PlatformsSegment.Len();
	const int32 DirectoryEnd = InFile.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, DirectoryStart);
	if(DirectoryEnd == INDEX_NONE)
	{
		return {};
	}

	const TArray<FString>* Platforms = InPlatformDirectories.Find(InFile.Mid(DirectoryStart, DirectoryEnd - DirectoryStart));
	return Platforms != nullptr ? *Platforms : TArray<FString>();
}

TArray<FString> FUBTValidator::FindFilesInDirectory(const FString& InDirectory, const FString& InWildcard) const
{
	TArray<FString> FoundFiles;
	IFileManager::Get().FindFiles(FoundFiles, *(InDirectory / InWildcard), true, false);
	return FoundFiles;
}

TMap<FString, TArray<FString>> FUBTValidator::GetDiscoveredPlatforms(const FString& InEngineDir) const
{
	// Same locations FDataDrivenPlatformInfoRegistry searches, rooted at InEngineDir
	TMap<FString, FString> InfoFilesByPlatform;
	TArray<FString> ConfigDirs;
	IFileManager::Get().FindFiles(ConfigDirs, *(InEngineDir / TEXT("Config") / TEXT("*")), false, true);
	for(const FString& ConfigDir : ConfigDirs)
	{
		InfoFilesByPlatform.Add(ConfigDir, InEngineDir / TEXT("Config") / ConfigDir / TEXT("DataDrivenPlatformInfo.ini"));
	}
	TArray<FString> PlatformDirs;
	IFileManager::Get().FindFiles(PlatformDirs, *(InEngineDir / TEXT("Platforms") / TEXT("*")), false, true);
	for(const FString& PlatformDir : PlatformDirs)
	{
		// Engine/Platforms/<Name> also exists for platforms whose info file is in Engine/Config/<Name>
		const FString InfoFile = InEngineDir / TEXT("Platforms") / PlatformDir / TEXT("Config") / TEXT("DataDrivenPlatformInfo.ini");
		if(IFileManager::Get().FileExists(*InfoFile))
		{
			InfoFilesByPlatform.Add(PlatformDir, InfoFile);
		}
	}

	// Keys are read like the registry does: plain, then prefixed with the host's ini platform name
	const FString HostPrefix = FString(ANSI_TO_TCHAR(FPlatformProperties::IniPlatformName())) + TEXT(":");
	auto GetInfoValue = [&HostPrefix](const FConfigFile& InInfo, const TCHAR* InKey, FString& OutValue)
	{
		return InInfo.GetString(TEXT("DataDrivenPlatformInfo"), InKey, OutValue)
			|| InInfo.GetString(TEXT("DataDrivenPlatformInfo"), *(HostPrefix + InKey), OutValue);
	};

	TMap<FString, FString> ParentByFolder;
	TMap<FString, FString> EnabledPlatformByFolder;
	for(const TPair<FString, FString>& InfoFile : InfoFilesByPlatform)
	{
		FString Contents;
		if(!FFileHelper::LoadFileToString(Contents, *InfoFile.Value))
		{
			continue;
		}

		FConfigFile Info;
		Info.ProcessInputFileContents(Contents, InfoFile.Value);

		FString IniParent;
		if(GetInfoValue(Info, TEXT("IniParent"), IniParent) && !IniParent.IsEmpty())
		{
			ParentByFolder.Add(InfoFile.Key, IniParent);
		}

		FString IsFakePlatform;
		FString IsEnabled;
		if((GetInfoValue(Info, TEXT("bIsFakePlatform"), IsFakePlatform) && IsFakePlatform.ToBool())
			|| !GetInfoValue(Info, TEXT("bIsEnabled"), IsEnabled) || !IsEnabled.ToBool())
		{
			continue;
		}

		FString UBTPlatformName;
		if(!GetInfoValue(Info, TEXT("UBTPlatformName"), UBTPlatformName) || UBTPlatformName.IsEmpty())
		{
			UBTPlatformName = InfoFile.Key;
		}
		EnabledPlatformByFolder.Add(InfoFile.Key, UBTPlatformName);
	}

	TMap<FString, TArray<FString>> Platforms;
	for(const TPair<FString, FString>& EnabledPlatform : EnabledPlatformByFolder)
	{
		// The visited set stops an IniParent cycle
		TSet<FString> VisitedFolders;
		for(FString Folder = EnabledPlatform.Key; !Folder.IsEmpty() && !VisitedFolders.Contains(Folder); Folder = ParentByFolder.FindRef(Folder))
		{
			VisitedFolders.Add(Folder);
			Platforms.FindOrAdd(Folder).AddUnique(EnabledPlatform.Value);
		}
	}
	return Platforms;
}

bool FUBTValidator::ResolveProjectTargets(const FString& InProjectFile, TMap<FString, FString>& OutTargetsByType) const
{
	const FString ProjectDir = FPaths::GetPath(InProjectFile);

	FString TargetInfo;
	TSharedPtr<FJsonObject> JsonObject;
	const TArray<TSharedPtr<FJsonValue>>* Targets = nullptr;
	if(!FFileHelper::LoadFileToString(TargetInfo, *FPaths::Combine(ProjectDir, TEXT("Intermediate"), TEXT("TargetInfo.json")))
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(TargetInfo), JsonObject) || !JsonObject.IsValid()
		|| !JsonObject->TryGetArrayField(TEXT("Targets"), Targets))
	{
		return false;
	}

	TMap<FString, TArray<FString>> NamesByType;
	TMap<FString, TArray<FString>> DefaultNamesByType;
	for(const TSharedPtr<FJsonValue>& TargetValue : *Targets)
	{
		const TSharedPtr<FJsonObject>* TargetObject = nullptr;
		FString Name;
		FString Type;
		if(TargetValue->TryGetObject(TargetObject) && (*TargetObject)->TryGetStringField(TEXT("Name"), Name) && (*TargetObject)->TryGetStringField(TEXT("Type"), Type))
		{
			NamesByType.FindOrAdd(Type).Add(Name);

			bool bDefaultTarget = false;
			if((*TargetObject)->TryGetBoolField(TEXT("DefaultTarget"), bDefaultTarget) && bDefaultTarget)
			{
				DefaultNamesByType.FindOrAdd(Type).Add(Name);
			}
		}
	}

	FConfigFile ProjectEngineConfig;
	FString ProjectEngineConfigContents;
	const FString ProjectEngineConfigPath = FPaths::Combine(ProjectDir, TEXT("Config"), TEXT("DefaultEngine.ini"));
	if(FFileHelper::LoadFileToString(ProjectEngineConfigContents, *ProjectEngineConfigPath))
	{
		ProjectEngineConfig.ProcessInputFileContents(ProjectEngineConfigContents, ProjectEngineConfigPath);
	}

	for(const TPair<FString, TArray<FString>>& Names : NamesByType)
	{
		const TArray<FString>* DefaultNames = DefaultNamesByType.Find(Names.Key);
		FString ConfigDefault;
		if(Names.Value.Num() == 1)
		{
			OutTargetsByType.Add(Names.Key, Names.Value[0]);
		}
		else if(DefaultNames != nullptr && DefaultNames->Num() == 1)
		{
			OutTargetsByType.Add(Names.Key, (*DefaultNames)[0]);
		}
		else if(ProjectEngineConfig.GetString(TEXT("/Script/BuildSettings.BuildSettings"), *FString::Printf(TEXT("Default%sTarget"), *Names.Key), ConfigDefault) && Names.Value.Contains(ConfigDefault))
		{
			OutTargetsByType.Add(Names.Key, ConfigDefault);
		}
		else
		{
			UE_LOGF(LogValidators, Log, "[%ls] %ls has several %ls targets and no default, skipping that type: %ls", *GetValidatorName(), *InProjectFile, *Names.Key, *FString::Join(Names.Value, TEXT(", ")));
		}
	}

	return true;
}

TSet<FString> FUBTValidator::ExtractUprojectFiles(const TArray<FString>& InFiles)
{
	TSet<FString> CheckedDirectories;
	TSet<FString> ProjectFiles;

	for(const FString& File : InFiles)
	{
		FString CurrentDir = FPaths::GetPath(File);

		while(!CurrentDir.IsEmpty())
		{
			bool bIsAlreadyInSet = false;
			CheckedDirectories.Add(CurrentDir, &bIsAlreadyInSet);
			if(bIsAlreadyInSet)
			{
				break;
			}

			for(const FString& Project : FindFilesInDirectory(CurrentDir, TEXT("*.uproject")))
			{
				ProjectFiles.Add(CurrentDir + "/" + Project);
			}

			CurrentDir = FPaths::GetPath(CurrentDir);
		}
	}

	return ProjectFiles;
}

FString FUBTValidator::CreateFileList(const TArray<FString>& InFiles, const FString& InDirectory)
{
	FGuid guid = FGuid::NewGuid();
	FString FileListPath = FPaths::ConvertRelativePathToFull(InDirectory + guid.ToString(EGuidFormats::DigitsWithHyphens) + TEXT(".txt"));

	FFileHelper::SaveStringArrayToFile(InFiles, *FileListPath, FFileHelper::EEncodingOptions::AutoDetect, &IFileManager::Get(), EFileWrite::FILEWRITE_None);

	return FileListPath;
}

TArray<FString> FUBTValidator::FilterFiles(const TArray<FString>& InFiles, const FString& InDirectory, const TArray<FString>& InExcludedDirectories)
{
	TArray<FString> Output;

	// Trailing slash so "Dir" does not match a sibling "DirSuffix"
	FString Directory{ InDirectory };
	FPaths::NormalizeDirectoryName(Directory);
	Directory += TEXT("/");

	TArray<FString> ExcludedDirectories;
	for(const FString& ExDir : InExcludedDirectories)
	{
		FString ExcludedDirectory{ ExDir };
		FPaths::NormalizeDirectoryName(ExcludedDirectory);
		ExcludedDirectories.Add(ExcludedDirectory + TEXT("/"));
	}

	for(const FString& InFile : InFiles)
	{
		FString File{ InFile };
		FPaths::NormalizeFilename(File);

		bool bSkip = false;
		for(const FString& ExDir : ExcludedDirectories)
		{
			if(File.StartsWith(*ExDir, ESearchCase::IgnoreCase))
			{
				bSkip = true;
				break;
			}
		}

		if(!bSkip && File.StartsWith(*Directory, ESearchCase::IgnoreCase))
		{
			Output.Add(File);
		}
	}

	return Output;
}

namespace UBTValidatorPrivate
{
	/** Utils.GetPlatformsInClass in UBT; false for UnrealPlatformClass.All and unknown classes. */
	bool GetPlatformsInClass(const FString& InPlatformClass, TArray<FString>& OutPlatforms)
	{
		if(InPlatformClass == TEXT("Desktop"))
		{
			// The platforms UBT registers with UnrealPlatformGroup.Desktop
			OutPlatforms.Append({ TEXT("Win64"), TEXT("Mac"), TEXT("Linux"), TEXT("LinuxArm64"), TEXT("WinGDK") });
			return true;
		}
		if(InPlatformClass == TEXT("Editor"))
		{
			OutPlatforms.Append({ TEXT("Win64"), TEXT("Linux"), TEXT("Mac") });
			return true;
		}
		if(InPlatformClass == TEXT("Server"))
		{
			OutPlatforms.Append({ TEXT("Win64"), TEXT("Linux"), TEXT("LinuxArm64"), TEXT("Mac") });
			return true;
		}
		return false;
	}

	/** Reads the arguments of one [SupportedPlatforms(...)] attribute; false when they allow every platform or cannot be read. */
	bool ParseSupportedPlatformsArguments(const FString& InArguments, TArray<FString>& OutPlatforms)
	{
		TArray<FString> Arguments;
		InArguments.ParseIntoArray(Arguments, TEXT(","));
		for(FString Argument : Arguments)
		{
			Argument.TrimStartAndEndInline();
			if(Argument.Len() > 2 && Argument.StartsWith(TEXT("\"")) && Argument.EndsWith(TEXT("\"")))
			{
				OutPlatforms.Add(Argument.Mid(1, Argument.Len() - 2));
			}
			else if(Argument.RemoveFromStart(TEXT("UnrealTargetPlatform.")) && !Argument.IsEmpty())
			{
				OutPlatforms.Add(Argument);
			}
			else if(!Argument.RemoveFromStart(TEXT("UnrealPlatformClass.")) || !GetPlatformsInClass(Argument, OutPlatforms))
			{
				return false;
			}
		}
		return !Arguments.IsEmpty();
	}

	/** Name and base class when InLine declares a class (only modifiers before 'class'). */
	bool ParseClassDeclaration(const FString& InLine, FString& OutName, FString& OutBase)
	{
		static const TSet<FString> Modifiers = { TEXT("public"), TEXT("internal"), TEXT("private"), TEXT("protected"), TEXT("abstract"), TEXT("sealed"), TEXT("partial"), TEXT("static") };

		TArray<FString> Words;
		InLine.Replace(TEXT(":"), TEXT(" : ")).Replace(TEXT("{"), TEXT(" { ")).ParseIntoArrayWS(Words);

		int32 ClassIndex = 0;
		while(ClassIndex < Words.Num() && Modifiers.Contains(Words[ClassIndex]))
		{
			++ClassIndex;
		}
		if(ClassIndex + 1 >= Words.Num() || Words[ClassIndex] != TEXT("class"))
		{
			return false;
		}

		OutName = Words[ClassIndex + 1];
		OutBase.Reset();
		if(ClassIndex + 3 < Words.Num() && Words[ClassIndex + 2] == TEXT(":"))
		{
			OutBase = Words[ClassIndex + 3];
			int32 BaseEnd;
			if(OutBase.FindChar(TEXT(','), BaseEnd))
			{
				OutBase.LeftInline(BaseEnd);
			}
			OutBase.RemoveFromStart(TEXT("UnrealBuildTool."));
		}
		return true;
	}
}

void FUBTValidator::ParseTargetClasses(const FString& InTargetSource, TMap<FString, FUBTTargetClassInfo>& OutClasses)
{
	const FString AttributeStart = TEXT("[SupportedPlatforms(");
	TArray<FString> SourceLines;
	InTargetSource.ParseIntoArrayLines(SourceLines);

	// Attributes seen since the last class declaration, they belong to the next one
	FUBTTargetClassInfo Pending;
	for(const FString& SourceLine : SourceLines)
	{
		FString Trimmed = SourceLine.TrimStartAndEnd();
		if(Trimmed.StartsWith(TEXT("//")))
		{
			continue;
		}

		if(Trimmed.StartsWith(AttributeStart))
		{
			Pending.bHasAttribute = true;

			// Arguments are string literals or enum values, none of which contain a ')'
			const int32 ArgumentsEnd = Trimmed.Find(TEXT(")"), ESearchCase::CaseSensitive, ESearchDir::FromStart, AttributeStart.Len());
			if(ArgumentsEnd == INDEX_NONE || !UBTValidatorPrivate::ParseSupportedPlatformsArguments(Trimmed.Mid(AttributeStart.Len(), ArgumentsEnd - AttributeStart.Len()), Pending.Platforms))
			{
				Pending.bAnyPlatform = true;
			}

			// The class declaration may follow on the same line
			const int32 AttributeEnd = Trimmed.Find(TEXT("]"), ESearchCase::CaseSensitive, ESearchDir::FromStart, AttributeStart.Len());
			Trimmed = AttributeEnd == INDEX_NONE ? FString() : Trimmed.Mid(AttributeEnd + 1).TrimStart();
		}

		FString ClassName;
		FString BaseClass;
		if(UBTValidatorPrivate::ParseClassDeclaration(Trimmed, ClassName, BaseClass))
		{
			FUBTTargetClassInfo& Info = OutClasses.Add(ClassName, MoveTemp(Pending));
			Info.BaseClass = BaseClass;
			Pending = FUBTTargetClassInfo();
		}
	}
}

bool FUBTValidator::GetProgramSupportedPlatforms(const FString& InTargetName, const FString& InTargetFile, TArray<FString>& OutPlatforms) const
{
	OutPlatforms.Reset();

	FString SourceDirectory = TEXT("Source/Programs");
	FPaths::NormalizeDirectoryName(SourceDirectory);

	TMap<FString, FUBTTargetClassInfo> Classes;
	TSet<FString> LoadedFiles;
	auto LoadClasses = [this, &Classes, &LoadedFiles](const FString& InFile)
	{
		bool bAlreadyLoaded = false;
		LoadedFiles.Add(InFile, &bAlreadyLoaded);
		FString Source;
		if(!bAlreadyLoaded && LoadTargetSource(InFile, Source))
		{
			ParseTargetClasses(Source, Classes);
		}
	};

	// Like UBT's rules assembly, a base class may be in any .Target.cs; look next to the target and in the folders above it
	auto FindClass = [this, &Classes, &LoadClasses, &InTargetFile, &SourceDirectory](const FString& InClassName) -> const FUBTTargetClassInfo*
	{
		FString Directory = FPaths::GetPath(InTargetFile);
		while(!Classes.Contains(InClassName) && Directory.Contains(SourceDirectory))
		{
			for(const FString& TargetFile : FindFilesInDirectory(Directory, TEXT("*.Target.cs")))
			{
				LoadClasses(Directory / TargetFile);
			}
			Directory = FPaths::GetPath(Directory);
		}
		return Classes.Find(InClassName);
	};

	LoadClasses(InTargetFile);
	FString ClassName = InTargetName + TEXT("Target");
	TSet<FString> VisitedClasses;
	while(!VisitedClasses.Contains(ClassName))
	{
		VisitedClasses.Add(ClassName);
		const FUBTTargetClassInfo* Info = FindClass(ClassName);
		if(Info == nullptr)
		{
			return false;
		}

		if(Info->bHasAttribute)
		{
			if(Info->bAnyPlatform)
			{
				return false;
			}
			for(const FString& Platform : Info->Platforms)
			{
				OutPlatforms.AddUnique(Platform);
			}
			return !OutPlatforms.IsEmpty();
		}

		// Without an attribute UBT uses the default of the target type, which is not known here
		if(Info->BaseClass.IsEmpty() || Info->BaseClass == TEXT("TargetRules") || Info->BaseClass == TEXT("TestTargetRules"))
		{
			return false;
		}
		ClassName = Info->BaseClass;
	}

	return false;
}

bool FUBTValidator::LoadTargetSource(const FString& InTargetFile, FString& OutSource) const
{
	return FFileHelper::LoadFileToString(OutSource, *InTargetFile);
}

void FUBTValidator::FilterProgramFiles(const TArray<FString>& InFiles, TArray<FString>& OutNotProgramFiles, TMap<FString, TArray<FString>>& OutProgramFiles, TMap<FString, FString>& OutProgramTargetFiles, TArray<FString>& OutUnassignedFiles)
{
	const FUBTValidatorDefinition* TypedDefinition = GetTypedDefinition<FUBTValidatorDefinition>();

	FString SourceDirectory = TEXT("Source/Programs");
	FPaths::NormalizeDirectoryName(SourceDirectory);

	for(const FString& File : InFiles)
	{
		// Overrides apply to any folder and every matching entry adds its target, so a folder can name several targets
		bool bOverrideFound = false;
		for(const FUBTProgramTargetOverride& Override : TypedDefinition->ProgramTargetOverrides)
		{
			FString OverrideDirectory = FConfiguration::Substitute(Override.Directory);
			FPaths::NormalizeDirectoryName(OverrideDirectory);
			if(File.StartsWith(OverrideDirectory + TEXT("/"), ESearchCase::IgnoreCase))
			{
				OutProgramFiles.FindOrAdd(Override.Target).AddUnique(File);
				bOverrideFound = true;
			}
		}

		if(bOverrideFound)
		{
			continue;
		}

		// if the file is not under the source directory
		if(!File.Contains(SourceDirectory))
		{
			OutNotProgramFiles.Add(File);
			continue;
		}

		FString CurrentDir = FPaths::GetPath(File);
		FPaths::NormalizeDirectoryName(CurrentDir);

		bool bBuildfound = false;
		bool bTargetFound = false;
		// Stops below Source/Programs, above it are the engine's own targets (e.g. Engine/Source/UnrealEditor.Target.cs)
		while(CurrentDir.Contains(SourceDirectory))
		{
			if(FindFilesInDirectory(CurrentDir, TEXT("*.Build.cs")).Num() > 0)
			{
				bBuildfound = true;
			}

			if(bBuildfound)
			{
				TArray<FString> TargetFiles = FindFilesInDirectory(CurrentDir, TEXT("*.Target.cs"));
				if(TargetFiles.Num() > 0)
				{
					for(const FString& Target : TargetFiles)
					{
						const FString TargetName = Target.Replace(TEXT(".Target.cs"), TEXT(""));
						OutProgramFiles.FindOrAdd(TargetName).Add(File);
						OutProgramTargetFiles.Add(TargetName, CurrentDir / Target);
					}
					bTargetFound = true;
					break;
				}
			}

			CurrentDir = FPaths::GetPath(CurrentDir);
		}

		if(!bTargetFound)
		{
			OutUnassignedFiles.Add(File);
		}
	}
}

void FUBTValidator::PrepareUBTOptions()
{
	const FUBTValidatorDefinition* TypedDefinition = GetTypedDefinition<FUBTValidatorDefinition>();

	if(TypedDefinition->Platforms.Num() > 0)
	{
		TMap<FString, FString> Options;
		Options.Reserve(TypedDefinition->Platforms.Num());

		FString* UserSelectedOption = FSubmitToolUserPrefs::Get()->ValidatorOptions.Find(OptionsProvider.GetUserPrefsKey(PlatformOptions));
		FString SelectedOption = UserSelectedOption != nullptr ? *UserSelectedOption : TypedDefinition->Platform;
		for(const FString& Platform : TypedDefinition->Platforms)
		{
			Options.Add(Platform, Platform);

			if(SelectedOption.IsEmpty())
			{
				SelectedOption = Platform;
			}
		}
		OptionsProvider.InitializeValidatorOptions(PlatformOptions, Options, SelectedOption, EValidatorOptionType::Standard);
	}

	if(TypedDefinition->Configurations.Num() > 0)
	{
		TMap<FString, FString> Options;
		Options.Reserve(TypedDefinition->Configurations.Num());

		FString* UserSelectedOption = FSubmitToolUserPrefs::Get()->ValidatorOptions.Find(OptionsProvider.GetUserPrefsKey(ConfigurationOptions));
		FString SelectedOption = UserSelectedOption != nullptr ? *UserSelectedOption : TypedDefinition->Configuration;
		for(const FString& Configuration : TypedDefinition->Configurations)
		{
			Options.Add(Configuration, Configuration);

			if(SelectedOption.IsEmpty())
			{
				SelectedOption = Configuration;
			}
		}
		OptionsProvider.InitializeValidatorOptions(ConfigurationOptions, Options, SelectedOption, EValidatorOptionType::Standard);
	}

	if(!TypedDefinition->bBuildAllTargetTypes && TypedDefinition->Targets.Num() > 0)
	{
		TMap<FString, FString> Options;
		Options.Reserve(TypedDefinition->Targets.Num());

		FString* UserSelectedOption = FSubmitToolUserPrefs::Get()->ValidatorOptions.Find(OptionsProvider.GetUserPrefsKey(TargetOptions));
		FString SelectedOption = UserSelectedOption != nullptr ? *UserSelectedOption : TypedDefinition->Target;
		for(const FString& Target : TypedDefinition->Targets)
		{
			Options.Add(Target, Target);

			if(SelectedOption.IsEmpty())
			{
				SelectedOption = Target;
			}
		}
		OptionsProvider.InitializeValidatorOptions(TargetOptions, Options, SelectedOption, EValidatorOptionType::Standard);
	}

	if(TypedDefinition->bUseStaticAnalyser)
	{
		TMap<FString, FString> Options;
		Options.Reserve(TypedDefinition->StaticAnalysers.Num());

		FString* UserSelectedOption = FSubmitToolUserPrefs::Get()->ValidatorOptions.Find(OptionsProvider.GetUserPrefsKey(StaticAnalyserOptions));
		FString SelectedOption = UserSelectedOption != nullptr ? *UserSelectedOption : TypedDefinition->StaticAnalyser;
		for(const FString& StaticAnalyser : TypedDefinition->StaticAnalysers)
		{
			Options.Add(StaticAnalyser, StaticAnalyser);

			if(SelectedOption.IsEmpty())
			{
				SelectedOption = StaticAnalyser;
			}
		}
		OptionsProvider.InitializeValidatorOptions(StaticAnalyserOptions, Options, SelectedOption, EValidatorOptionType::Standard);
	}
}
