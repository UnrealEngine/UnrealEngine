// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorCommandletValidator.h"

#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/StringOutputDevice.h"

#include "CommandLine/CmdLineParameters.h"

#include "Configuration/Configuration.h"
#include "Logging/SubmitToolLog.h"
#include "Models/ModelInterface.h"
#include "Models/SubmitToolUserPrefs.h"
#include "SubmitToolUtils.h"

#include "ProjectEditorRecords.h"


FEditorCommandletValidator::FEditorCommandletValidator(const FName& InNameId, const FSubmitToolParameters& InParameters, TSharedRef<FSubmitToolServiceProvider> InServiceProvider, const FString& InDefinition) :
	FValidatorRunExecutable(InNameId, InParameters, InServiceProvider, InDefinition)
{
	ParseDefinition(InDefinition);
}

void FEditorCommandletValidator::ParseDefinition(const FString& InDefinition)
{
	FStringOutputDevice Errors;
	Definition = MakeUnique<FEditorCommandletValidatorDefinition>();
	FEditorCommandletValidatorDefinition* ModifyableDefinition = const_cast<FEditorCommandletValidatorDefinition*>(GetTypedDefinition<FEditorCommandletValidatorDefinition>());
	FEditorCommandletValidatorDefinition::StaticStruct()->ImportText(*InDefinition, ModifyableDefinition, nullptr, 0, &Errors, FEditorCommandletValidatorDefinition::StaticStruct()->GetName());

	if(!Errors.IsEmpty())
	{
		UE_LOG(LogSubmitTool, Error, TEXT("[%s] Error loading parameter file %s"), *GetValidatorName(), *Errors);
		FModelInterface::SetErrorState();
	}
}

bool FEditorCommandletValidator::Activate()
{
	FEditorCommandletValidatorDefinition* ModifiableDefinition = const_cast<FEditorCommandletValidatorDefinition*>(GetTypedDefinition<FEditorCommandletValidatorDefinition>());
	ModifiableDefinition->EditorRecordsFile = FConfiguration::Substitute(ModifiableDefinition->EditorRecordsFile);
	ModifiableDefinition->bValidateExecutableExists = false;

	return FValidatorRunExecutable::Activate();
}

bool FEditorCommandletValidator::Validate(const FString& InCLDescription, const TArray<FSourceControlStateRef>& InFilteredFilesInCL, const TArray<const FTag*>& InTags)
{
	TMap<FString, FEditorParameters> EditorParameters;
	GetEditorsForPaths(InFilteredFilesInCL, EditorParameters);

	bool bProcessesStarted = false;
	for (const TPair<FString, FEditorParameters>& EditorParametersSet : EditorParameters)
	{
		bProcessesStarted |= QueueProcess(EditorParametersSet.Key, EditorParametersSet.Value.EditorExePath, EditorParametersSet.Value.EditorArguments);
	}

	return bProcessesStarted;
}

void FEditorCommandletValidator::GetEditorsForPaths(const TArray<FSourceControlStateRef>& InFilteredFilesInCL, TMap<FString, FEditorParameters>& OutProjectEditorParameters) const
{
	const FEditorCommandletValidatorDefinition* TypedDefinition = GetTypedDefinition<FEditorCommandletValidatorDefinition>();

	TSharedPtr<FJsonObject> Projects;
	TSharedPtr<FJsonObject> SubProjects;

	if (!TypedDefinition->EditorRecordsFile.IsEmpty())
	{
		FProjectEditorRecord RecordsFile = FProjectEditorRecord::Load();

		const TSharedPtr<FJsonObject>* ProjectsPtr;
		if (RecordsFile.ProjectEditorJson->TryGetObjectField(FProjectEditorRecord::ProjectsProperty, ProjectsPtr))
		{
			Projects = *ProjectsPtr;
		}

		const TSharedPtr<FJsonObject>* SubProjectsPtr;
		if (RecordsFile.ProjectEditorJson->TryGetObjectField(FProjectEditorRecord::SubProjectProperty, SubProjectsPtr))
		{
			SubProjects = *SubProjectsPtr;
		}
	}

	TMap<FString, TArray<FSourceControlStateRef>> ProjectSet;
	TMap<FString, TArray<FSourceControlStateRef>> SubProjectSet;
	SortFilesByProjects(InFilteredFilesInCL, ProjectSet, SubProjectSet);

	for (const TPair<FString, TArray<FSourceControlStateRef>>& UProjectFiles : ProjectSet)
	{
		FEditorParameters EditorParams;
		EditorParams.EditorArguments = FConfiguration::Substitute(TypedDefinition->ExecutableArguments).Replace(TEXT("$(ProjectName)"), *FPaths::GetBaseFilename(UProjectFiles.Key));

		if (Projects && Projects->HasTypedField(UProjectFiles.Key, EJson::Object))
		{
			EditorParams.EditorExePath = Projects->GetObjectField(UProjectFiles.Key)->GetStringField(FProjectEditorRecord::EngineLocationProperty);
		}
		else
		{
			if (TypedDefinition->ExecutableCandidates.Num() != 0)
			{
				EditorParams.EditorExePath = OptionsProvider.GetSelectedOptionValue(ExecutableOptions);
			}
			else
			{
				EditorParams.EditorExePath = TypedDefinition->ExecutablePath;
			}
		}

		const FString& PluginsAdditionalArgs = GetEnableDisablePluginArguments(UProjectFiles.Value);
		if (!PluginsAdditionalArgs.IsEmpty())
		{
			EditorParams.EditorArguments.Append(TEXT(" ") + PluginsAdditionalArgs);
		}

		OutProjectEditorParameters.Add(FPaths::GetBaseFilename(UProjectFiles.Key), MoveTemp(EditorParams));
	}

	for (const TPair<FString, TArray<FSourceControlStateRef>>& SubProjectFiles : SubProjectSet)
	{
		FEditorParameters EditorParams;
		EditorParams.EditorArguments = FConfiguration::Substitute(TypedDefinition->ExecutableArguments).Replace(TEXT("$(ProjectName)"), *TypedDefinition->MainProject);

		if (SubProjects && SubProjects->HasTypedField(SubProjectFiles.Key, EJson::Object))
		{
			const TSharedPtr<FJsonObject> SubProjectJson = SubProjects->GetObjectField(SubProjectFiles.Key);

			if (SubProjectJson->HasTypedField(FProjectEditorRecord::EpicAppProperty, EJson::String))
			{
				EditorParams.EditorArguments.Append(TEXT(" -epicapp=") + SubProjectJson->GetStringField(FProjectEditorRecord::EpicAppProperty));
			}

			if (SubProjectJson->HasTypedField(FProjectEditorRecord::BaseDirProperty, EJson::String))
			{
				EditorParams.EditorArguments.Append(TEXT(" -BaseDir=") + SubProjectJson->GetStringField(FProjectEditorRecord::BaseDirProperty));
			}

			EditorParams.EditorExePath = SubProjectJson->GetStringField(FProjectEditorRecord::EngineLocationProperty);
		}
		else
		{
			if (TypedDefinition->ExecutableCandidates.Num() != 0)
			{
				EditorParams.EditorExePath = OptionsProvider.GetSelectedOptionValue(ExecutableOptions);
			}
			else
			{
				EditorParams.EditorExePath = TypedDefinition->ExecutablePath;
			}
		}

		const FString& PluginsAdditionalArgs = GetEnableDisablePluginArguments(SubProjectFiles.Value);
		if (!PluginsAdditionalArgs.IsEmpty())
		{
			EditorParams.EditorArguments.Append(TEXT(" ") + PluginsAdditionalArgs);
		}

		EditorParams.EditorArguments.Append(TEXT(" -ValkyrieProject=") + SubProjectFiles.Key);

		OutProjectEditorParameters.Add(FPaths::GetBaseFilename(SubProjectFiles.Key), MoveTemp(EditorParams));
	}
}


void FEditorCommandletValidator::SortFilesByProjects(const TArray<FSourceControlStateRef>& InFiles, TMap<FString, TArray<FSourceControlStateRef>>& OutProjects, TMap<FString, TArray<FSourceControlStateRef>>& OutSubProjects) const
{
	for (const FSourceControlStateRef& File : InFiles)
	{
		if (FSubmitToolUtils::IsFileInHierarchy(TEXT("*.uefnproject"), File->GetFilename()) || FSubmitToolUtils::IsFileInHierarchy(TEXT("*.uproject"), File->GetFilename()))
		{
			FString CurrentDir = FPaths::GetPath(File->GetFilename());
			while (!CurrentDir.IsEmpty())
			{
				TArray<FString> Projects;
				TArray<FString> SubProjects;
				IFileManager::Get().FindFiles(SubProjects, *(CurrentDir / TEXT("*.uefnproject")), true, false);
				IFileManager::Get().FindFiles(Projects, *(CurrentDir / TEXT("*.uproject")), true, false);

				if (SubProjects.Num() > 0)
				{
					TArray<FSourceControlStateRef>& Filelist = OutSubProjects.FindOrAdd(CurrentDir + "/" + SubProjects[0]);
					Filelist.Add(File);
					break;
				}
				else if (Projects.Num() > 0)
				{
					TArray<FSourceControlStateRef>& Filelist = OutProjects.FindOrAdd(CurrentDir + "/" + Projects[0]);
					Filelist.Add(File);
					break;
				}
				else
				{
					CurrentDir = FPaths::GetPath(CurrentDir);
				}
			}
		}
	}
}

FString FEditorCommandletValidator::GetEnableDisablePluginArguments(const TArray<FSourceControlStateRef>& InFilesInCL) const
{
	TMap<FSourceControlStateRef, int8> AddRemoveBalance;
	for (const FSourceControlStateRef& File : InFilesInCL)
	{
		if (File->GetFilename().EndsWith(TEXT(".uplugin")))
		{
			if (File->IsAdded())
			{
				int8& CurrentBalance = AddRemoveBalance.FindOrAdd(File);
				++CurrentBalance;
			}
			else if (File->IsDeleted())
			{
				int8& CurrentBalance = AddRemoveBalance.FindOrAdd(File);
				--CurrentBalance;
			}
		}
	}

	TStringBuilder<256> PluginsToEnable;
	TStringBuilder<256> PluginsToDisable;

	for (const TPair<FSourceControlStateRef, int8>& Balance : AddRemoveBalance)
	{
		if (Balance.Value > 0)
		{
			if (PluginsToEnable.Len() > 0)
			{
				PluginsToEnable.Append(TEXT(","));
			}

			PluginsToEnable.Append(FPaths::GetBaseFilename(Balance.Key->GetFilename()));
		}
		else if (Balance.Value < 0)
		{
			if (PluginsToDisable.Len() > 0)
			{
				PluginsToDisable.Append(TEXT(","));
			}

			PluginsToDisable.Append(FPaths::GetBaseFilename(Balance.Key->GetFilename()));
		}
	}

	FString CommandlineExtraArgs;

	if (PluginsToDisable.Len() > 0)
	{
		CommandlineExtraArgs.Append(FString::Printf(TEXT("-DisablePlugins=%s"), PluginsToDisable.ToString()));
	}

	if (PluginsToEnable.Len() > 0)
	{
		if (CommandlineExtraArgs.Len() != 0)
		{
			CommandlineExtraArgs.Append(FString::Printf(TEXT(" "), PluginsToDisable.ToString()));
		}

		CommandlineExtraArgs.Append(FString::Printf(TEXT("-EnablePlugins=%s"), PluginsToEnable.ToString()));
	}

	return CommandlineExtraArgs;
}
