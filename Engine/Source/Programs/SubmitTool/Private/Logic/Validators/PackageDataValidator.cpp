// Copyright Epic Games, Inc. All Rights Reserved.

#include "PackageDataValidator.h"

#include "Models/ModelInterface.h"
#include "UObject/PackageTrailer.h"
#include "VirtualizationUtilities.h"

FPackageDataValidator::FPackageDataValidator(const FName& InNameId, const FSubmitToolParameters& InParameters, TSharedRef<FSubmitToolServiceProvider> InServiceProvider, const FString& InDefinition)
	: FValidatorBase(InNameId, InParameters, InServiceProvider, InDefinition)
{
	ParseDefinition(InDefinition);
}

void FPackageDataValidator::ParseDefinition(const FString& InDefinition)
{
	FStringOutputDevice Errors;
	
	FPackageDataValidatorDefinition* DefinitionToLoad = new FPackageDataValidatorDefinition;
	FPackageDataValidatorDefinition::StaticStruct()->ImportText(*InDefinition, DefinitionToLoad, nullptr, 0, &Errors, FPackageDataValidatorDefinition::StaticStruct()->GetName());
	
	Definition.Reset(DefinitionToLoad);

	if (!Errors.IsEmpty())
	{
		UE_LOG(LogSubmitTool, Error, TEXT("[%s] Error loading parameter file %s"), *GetValidatorName(), *Errors);
		FModelInterface::SetErrorState();
	}
}

bool FPackageDataValidator::Validate(const FString& InCLDescription, const TArray<FSourceControlStateRef>& InFilteredFilesInCL, const TArray<const FTag*>& InTags)
{
	if (CurrentJobs.IsEmpty() == false) // Could consider changing this to an assert when we are confident that it won't trigger
	{
		LogFailure(FString::Printf(TEXT("[%s] attempting to run a new validation while a previous validation pass is still running!"), *GetValidatorName()));
		return false;
	}

	CheckForVirtualizedContent(InFilteredFilesInCL); // Launches a single job

	// If we have no running work then the validation is complete
	if (CurrentJobs.IsEmpty())
	{
		ValidationFinished(true);
	}

	return true;
}

void FPackageDataValidator::CheckForVirtualizedContent(const TArray<FSourceControlStateRef>& InFilteredFilesInCL)
{
	TUniquePtr<FJob> Job = MakeUnique<FJob>();

	const FPackageDataValidatorDefinition* TypedDefinition = GetTypedDefinition<FPackageDataValidatorDefinition>();
	check(TypedDefinition != nullptr);

	// We could consider launching a task per entry in ExcludedExtensions if this validator ever becomes a bottleneck
	Job->Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, InFilteredFilesInCL, ExcludedExtensions = TypedDefinition->ExcludedExtensions, &CancelToken = Job->CancelToken]() -> bool
		{
			bool bValid = true;

			for (const FSourceControlStateRef& FileState : InFilteredFilesInCL)
			{
				for(const FString& Extension : ExcludedExtensions)
				{
					if (CancelToken.IsCanceled())
					{
						break;
					}

					FString ProjectFilePath;
					FString PluginFilePath;

					if (UE::Virtualization::Utils::TryFindProject(FileState->GetFilename(), Extension, ProjectFilePath, PluginFilePath))
					{
						// Note we cannot use the asset registry in the SubmitTool as without the proper mount points we can
						// only work with absolute file paths so we need to load the package trailer to tell if the package
						// has virtualized data or not.
						UE::FPackageTrailer Trailer;
						if (UE::FPackageTrailer::TryLoadFromFile(FileState->GetFilename(), Trailer))
						{
							if (Trailer.GetNumPayloads(UE::EPayloadStorageType::Virtualized) > 0)
							{
								LogFailure(FString::Printf(TEXT("[%s] %s has virtualized content and will not work for a '%s' project, please rehydrate!"), *GetValidatorName(), *FileState->GetFilename(), *Extension));
								bValid = false;
							}
						}
					}
				}
			}

			return bValid;
		});

	CurrentJobs.Add(MoveTemp(Job));
}

void FPackageDataValidator::Tick(float InDeltaTime)
{
	FValidatorBase::Tick(InDeltaTime);

	if (HasWorkPending())
	{
		return;
	}

	bool bAllValidationsSuccessful = true;

	for (const TUniquePtr<FJob>& Job : CurrentJobs)
	{
		if (Job && Job->Task.GetResult() == false)
		{
			
			bAllValidationsSuccessful = false;
		}
	}

	ValidationFinished(bAllValidationsSuccessful);

	CurrentJobs.Empty();
}

void FPackageDataValidator::StopInternalValidations()
{
	// First, signal that the validation has been canceled to all running jobs.
	for (const TUniquePtr<FJob>& Job : CurrentJobs)
	{
		if (Job)
		{
			Job->CancelToken.Cancel();
		}
	}

	// Secondly, wait on any job that is still running until their cancellation is complete.
	for (const TUniquePtr<FJob>& Job : CurrentJobs)
	{
		if (Job)
		{
			Job->Task.Wait();
		}
	}

	// Lastly we can clean up the jobs.
	CurrentJobs.Empty();
}

bool FPackageDataValidator::HasWorkPending() const
{
	for (const TUniquePtr<FJob>& Job : CurrentJobs)
	{
		if (Job && Job->Task.IsCompleted() == false)
		{
			return true;
		}
	}

	return false;
}

