// Copyright Epic Games, Inc. All Rights Reserved.

#include "JsonValidator.h"

#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "Models/ModelInterface.h"

FJsonValidator::FJsonValidator(const FName& InNameId, const FSubmitToolParameters& InParameters, TSharedRef<FSubmitToolServiceProvider> InServiceProvider, const FString& InDefinition) :
	FValidatorBase(InNameId, InParameters, InServiceProvider, InDefinition)
{
}

bool FJsonValidator::Validate(const FString& InCLDescription, const TArray<FSourceControlStateRef>& InFilteredFilesInCL, const TArray<const FTag*>& InTags)
{
	TArray<FString> JsonFilenames;
	for (const FSourceControlStateRef& File : InFilteredFilesInCL)
	{
		JsonFilenames.Add(File->GetFilename());
	}

	CurrentJob = MakeUnique<FJob>();

	CurrentJob->Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, JsonFilenames, &CancelToken = CurrentJob->CancelToken]() -> bool
		{
			bool bValid = true;

			for (const FString& Filename : JsonFilenames)
			{
				if (CancelToken.IsCanceled())
				{
					break;
				}

				FString JSON;
				if (!FFileHelper::LoadFileToString(JSON, *Filename))
				{
					LogFailure(FString::Printf(TEXT("[%s] %s could not be loaded"), *GetValidatorName(), *Filename));
					bValid = false;
					continue;
				}

				TSharedRef<TJsonReader<>> JsonReader = TJsonReaderFactory<>::Create(JSON);
				TSharedPtr<FJsonObject> JsonObject;
				if (!FJsonSerializer::Deserialize(JsonReader, JsonObject) || !JsonObject.IsValid())
				{
					const FString& Error = JsonReader->GetErrorMessage();
					LogFailure(FString::Printf(TEXT("[%s] %s is an invalid JSON file: %s"), *GetValidatorName(), *Filename, *Error));
					bValid = false;
				}
			}

			return bValid;
		});

	return true;
}

void FJsonValidator::Tick(float InDeltaTime)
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

void FJsonValidator::StopInternalValidations()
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

bool FJsonValidator::HasWorkPending() const
{
	if (CurrentJob && CurrentJob->Task.IsCompleted() == false)
	{
		return true;
	}
	return false;
}

