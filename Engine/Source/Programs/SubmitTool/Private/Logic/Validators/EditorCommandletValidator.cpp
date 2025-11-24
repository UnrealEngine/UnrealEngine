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
#include "SubmitToolCoreUtils.h"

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

bool FEditorCommandletValidator::Validate(const FString& InCLDescription, const TArray<FSCFileRef>& InFilteredFilesInCL, const TArray<const FTag*>& InTags)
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

void FEditorCommandletValidator::GetEditorsForPaths(const TArray<FSCFileRef>& InFilteredFilesInCL, TMap<FString, FEditorParameters>& OutProjectEditorParameters) const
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

	TMap<FString, TArray<FSCFileRef>> ProjectSet;
	TMap<FString, TArray<FSCFileRef>> SubProjectSet;
	SortFilesByProjects(InFilteredFilesInCL, ProjectSet, SubProjectSet);

	for (const TPair<FString, TArray<FSCFileRef>>& UProjectFiles : ProjectSet)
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
			EditorParams.EditorArguments.Append(PluginsAdditionalArgs);
		}

		if (!TypedDefinition->FromEditorOnlyArguments.IsEmpty() && FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::EditorFlag))
		{
			EditorParams.EditorArguments.Append(TEXT(" "));
			EditorParams.EditorArguments.Append(TypedDefinition->FromEditorOnlyArguments);
		}

		OutProjectEditorParameters.Add(FPaths::GetBaseFilename(UProjectFiles.Key), MoveTemp(EditorParams));
	}

	for (const TPair<FString, TArray<FSCFileRef>>& SubProjectFiles : SubProjectSet)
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
			EditorParams.EditorArguments.Append(PluginsAdditionalArgs);
		}

		if (!TypedDefinition->FromEditorOnlyArguments.IsEmpty() && FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::EditorFlag))
		{
			EditorParams.EditorArguments.Append(TEXT(" "));
			EditorParams.EditorArguments.Append(TypedDefinition->FromEditorOnlyArguments);
		}

		EditorParams.EditorArguments.Append(TEXT(" -ValkyrieProject=") + SubProjectFiles.Key);

		OutProjectEditorParameters.Add(FPaths::GetBaseFilename(SubProjectFiles.Key), MoveTemp(EditorParams));
	}
}


void FEditorCommandletValidator::SortFilesByProjects(const TArray<FSCFileRef>& InFiles, TMap<FString, TArray<FSCFileRef>>& OutProjects, TMap<FString, TArray<FSCFileRef>>& OutSubProjects) const
{
	for (const FSCFileRef& File : InFiles)
	{
		if (FSubmitToolCoreUtils::IsFileInHierarchy(TEXT("*.uefnproject"), File->GetFilename()) || FSubmitToolCoreUtils::IsFileInHierarchy(TEXT("*.uproject"), File->GetFilename()))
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
					TArray<FSCFileRef>& Filelist = OutSubProjects.FindOrAdd(CurrentDir + "/" + SubProjects[0]);
					Filelist.Add(File);
					break;
				}
				else if (Projects.Num() > 0)
				{
					TArray<FSCFileRef>& Filelist = OutProjects.FindOrAdd(CurrentDir + "/" + Projects[0]);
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

FString FEditorCommandletValidator::GetEnableDisablePluginArguments(const TArray<FSCFileRef>& InFilesInCL) const
{
	TMap<FSCFileRef, int8> AddRemoveBalance;
	for (const FSCFileRef& File : InFilesInCL)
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

	const FEditorCommandletValidatorDefinition* TypedDefinition = GetTypedDefinition<FEditorCommandletValidatorDefinition>();
	TArray<FString> PluginsToEnable = TypedDefinition->EnablePlugins;
	TArray<FString> PluginsToDisable = TypedDefinition->DisablePlugins;

	for (const TPair<FSCFileRef, int8>& Balance : AddRemoveBalance)
	{
		if (Balance.Value > 0)
		{
			PluginsToEnable.Add(FPaths::GetBaseFilename(Balance.Key->GetFilename()));
		}
		else if (Balance.Value < 0)
		{
			PluginsToDisable.Add(FPaths::GetBaseFilename(Balance.Key->GetFilename()));
		}
	}

	FString CommandlineExtraArgs;

	if (PluginsToDisable.Num() > 0)
	{
		CommandlineExtraArgs.Append(FString::Printf(TEXT(" -DisablePlugins=%s"), *FString::Join(PluginsToDisable, TEXT(","))));
	}

	if (PluginsToEnable.Num() > 0)
	{
		CommandlineExtraArgs.Append(FString::Printf(TEXT(" -EnablePlugins=%s"), *FString::Join(PluginsToEnable, TEXT(","))));
	}

	return CommandlineExtraArgs;
}
