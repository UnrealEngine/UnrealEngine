// Copyright Epic Games, Inc. All Rights Reserved.

#include "ShaderValidator.h"

#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ShaderCompilerCommon.h"

#include "CommandLine/CmdLineParameters.h"

#include "Configuration/Configuration.h"
#include "Logging/SubmitToolLog.h"
#include "Models/ModelInterface.h"
#include "Models/SubmitToolUserPrefs.h"


FShaderValidator::FShaderValidator(const FName& InNameId, const FSubmitToolParameters& InParameters, TSharedRef<FSubmitToolServiceProvider> InServiceProvider, const FString& InDefinition) :
	FValidatorBase(InNameId, InParameters, InServiceProvider, InDefinition)
{
}

bool FShaderValidator::Validate(const FString& InCLDescription, const TArray<FSourceControlStateRef>& InFilteredFilesInCL, const TArray<const FTag*>& InTags)
{
	// Get the list of files to validate. This is already filtered in [Validator.Shader]:IncludeFilesWithExtension and [Validator.Shader]:IncludeFilesInDirectory.
	TArray<FString> ShaderFilenames;
	for(const FSourceControlStateRef& File : InFilteredFilesInCL)
	{
		ShaderFilenames.Add(File->GetFilename());
	}

	// We could consider launching a task per entry in ExcludedExtensions if this validator ever becomes a bottleneck
	CurrentJob = MakeUnique<FJob>();

	CurrentJob->Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, ShaderFilenames, &CancelToken = CurrentJob->CancelToken]() -> bool
		{
			bool bValid = true;

			for (const FString& Filename : ShaderFilenames)
			{
				if (CancelToken.IsCanceled())
				{
					break;
				}

				FString ShaderSourceCode;
				if (!FFileHelper::LoadFileToString(ShaderSourceCode, *Filename))
				{
					LogFailure(FString::Printf(TEXT("[%s] %s could not be loaded"), *GetValidatorName(), *Filename));
					bValid = false;
					continue;
				}

				TArray<FString> Errors;
				if (!UE::ShaderCompilerCommon::ValidateShaderAgainstKnownIssues(ShaderSourceCode, Errors, *Filename))
				{
					TStringBuilder<4096> ErrorStringBuilder;
					for (const FString& Error : Errors)
					{
						ErrorStringBuilder.Appendf(TEXT("\n%s"), *Error);
					}
					LogFailure(FString::Printf(TEXT("[%s] %s has validation errors:%s"), *GetValidatorName(), *Filename, ErrorStringBuilder.ToString()));
					bValid = false;
				}
			}

			return bValid;
		});

	return true;
}

void FShaderValidator::Tick(float InDeltaTime)
{
	FValidatorBase::Tick(InDeltaTime);

	if (HasWorkPending())
	{
		return;
	}

	const bool bAllValidationsSuccessful = !(CurrentJob && CurrentJob->Task.GetResult() == false);
	ValidationFinished(bAllValidationsSuccessful);

	CurrentJob.Reset();
}

void FShaderValidator::StopInternalValidations()
{
	if (CurrentJob)
	{
		// First, signal that the validation has been canceled to all running jobs.
		CurrentJob->CancelToken.Cancel();

		// Secondly, wait on any job that is still running until their cancellation is complete.
		CurrentJob->Task.Wait();

		// Lastly we can clean up the jobs.
		CurrentJob.Reset();
	}
}

bool FShaderValidator::HasWorkPending() const
{
	if (CurrentJob && CurrentJob->Task.IsCompleted() == false)
	{
		return true;
	}
	return false;
}

