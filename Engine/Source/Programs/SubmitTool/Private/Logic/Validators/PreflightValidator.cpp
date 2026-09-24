// Copyright Epic Games, Inc. All Rights Reserved.

#include "PreflightValidator.h"

#include "Logic/Services/Interfaces/IPreflightService.h"
#include "Logic/Services/Interfaces/ITagService.h"
#include "Logic/Validators/ValidatorFactory.h"
#include "Logging/SubmitToolLog.h"
#include "Internationalization/Regex.h"
#include "Models/ModelInterface.h"
#include "Misc/StringOutputDevice.h"
#include "Models/Tag.h"
#include "SubmitToolCoreUtils.h"

#include "HAL/PlatformProcess.h"
#include "View/SubmitToolStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"

REGISTER_VALIDATOR_TYPE(SubmitToolParseConstants::PreflightValidator, FPreflightValidator)

#define LOCTEXT_NAMESPACE "PreflightValidator"

FPreflightValidator::FPreflightValidator(const FName& InNameId, const FSubmitToolParameters& InParameters, TSharedRef<FSubmitToolServiceProvider> InServiceProvider, const FString& InDefinition)
: FValidatorBase(InNameId, InParameters, InServiceProvider, InDefinition)
{
	ParseDefinition(InDefinition);
}

bool FPreflightValidator::Activate()
{
	bIsValidSetup = FValidatorBase::Activate();
	PreflightTag = ServiceProvider.Pin()->GetService<ITagService>()->GetTagOfSubtype(TEXT("preflight"));

	bIsValidSetup = bIsValidSetup && PreflightTag != nullptr;

	return bIsValidSetup;
}

bool FPreflightValidator::IsWaitingForTagValidation() const
{
	return PreflightTag != nullptr && PreflightTag->GetTagState() != ETagState::Success;
}

bool FPreflightValidator::CanStartTask() const
{
	return FValidatorBase::CanStartTask() && !IsWaitingForTagValidation();
}

FString FPreflightValidator::GetQueuedStatusDetail() const
{
	return IsWaitingForTagValidation() ? FString(TEXT("Waiting Preflight Tag")) : FString();
}


void FPreflightValidator::ParseDefinition(const FString& InDefinition)
{
	FStringOutputDevice Errors;
	Definition = MakeUnique<FPreflightValidatorDefinition>();
	FPreflightValidatorDefinition* ModifiableDefinition = const_cast<FPreflightValidatorDefinition*>(GetTypedDefinition<FPreflightValidatorDefinition>());
	FPreflightValidatorDefinition::StaticStruct()->ImportText(*InDefinition, ModifiableDefinition, nullptr, 0, &Errors, FPreflightValidatorDefinition::StaticStruct()->GetName());

	if (!Errors.IsEmpty())
	{
		UE_LOGF(LogSubmitTool, Error, "[%ls] Error loading parameter file %ls", *GetValidatorName(), *Errors);
		FModelInterface::SetErrorState();
	}
}

bool FPreflightValidator::Validate(const FString& InCLDescription, const TArray<FSCFileRef>& InFilteredFilesInCL, const TArray<const FTag*>& InTags)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPreflightValidator::Validate);

	bRequestedDigestRefresh = false;

	if(!PreflightTag->IsEnabled() || PreflightTag->GetValues().Num() == 0)
	{
		Skip();
		return true;
	}
	else
	{
		for(const FString& PreflightId : PreflightTag->GetValues())
		{
			if(PreflightId.Equals(TEXT("skip"), ESearchCase::IgnoreCase) || PreflightId.Equals(TEXT("none"), ESearchCase::IgnoreCase))
			{
				// if we have at least one skip or none value, skip the validation altogether
				Skip();
				return true;
			}
		}
	}
	TSharedPtr<IPreflightService> PreflightService = ServiceProvider.Pin()->GetService<IPreflightService>();
	if(!PreflightUpdateHandler.IsValid())
	{
		PreflightUpdateHandler = PreflightService->OnPreflightDataUpdated.AddRaw(this, &FPreflightValidator::ValidatePreflights);
	}

	// If horde connections fails in a way that cannot be recovered, fail the validator
	if (!HordeConnectionFailedHandler.IsValid())
	{
		HordeConnectionFailedHandler = PreflightService->OnHordeConnectionFailed.AddLambda([this](){ ValidationFinished(false); });
	}

	if(PreflightService->GetPreflightData().IsValid())
	{
		if (!PreflightService->SelectPreflightTemplate(SuggestedTemplate))
		{
			SuggestedTemplate.Template = ServiceProvider.Pin()->GetService<IPreflightService>()->GetDefaultPreflightTemplate();
		}
		ValidatePreflights(PreflightService->GetPreflightData(), PreflightService->GetUnlinkedPreflights());
	}

	return true;
}

const FString FPreflightValidator::GetPopupMessageWhenFailedText() const
{
	const FString FailedPreflightProp = TEXT("$(FailedPreflightUrls)");

	if(Definition->PopupMessageWhenFailed.Contains(FailedPreflightProp))
	{
		TSharedPtr<IPreflightService> PreflightService = ServiceProvider.Pin()->GetService<IPreflightService>();

		TStringBuilder<1024> PreflightURLs;

		for (const FPreflightData* PreflightData : PreflightService->GetTaggedPreflights())
		{
			if (PreflightData != nullptr && (PreflightData->CachedResults.State != EPreflightState::Completed || PreflightData->CachedResults.Outcome != EPreflightOutcome::Success))
			{
				if (PreflightURLs.Len() != 0)
				{
					PreflightURLs << TEXT(" - ");
				}
				PreflightURLs << GetURLTextblock(PreflightData->ID);
			}
		}

		return Definition->PopupMessageWhenFailed.Replace(*FailedPreflightProp, PreflightURLs.ToString());
	}

	return Definition->PopupMessageWhenFailed;
}

	const FString FPreflightValidator::GetURLTextblock(const FString& InPFId) const
	{
		return FString::Printf(TEXT("<a id=\"browser\" style=\"Hyperlink\" href=\"%sjob/%s\">%s</>"), *SubmitToolParameters.HordeParameters.HordeServerAddress, *InPFId, *InPFId);
	}

TSharedPtr<SWidget> FPreflightValidator::GetValidatorUI() const
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(2.0f, 0.0f, 2.0f, 0.0f)
		[
			SNew(SBox)
			.MaxDesiredWidth(35)
			[
				SNew(SButton)
				.ContentPadding(-5)
				// Slate evaluates this every frame the row paints, so it must stay O(1):
				// GetTaggedPreflights() compiles a regex per tag value. A tag holding something that is
				// not a job id leaves the button enabled but inert, which OnClicked handles.
				.IsEnabled_Lambda([this] { return PreflightTag != nullptr && PreflightTag->GetValues().Num() != 0; })
				.IsFocusable(true)
				.ToolTipText(LOCTEXT("OpenPreflightTooltip", "Open the most recent preflight for this changelist in your web browser."))
				.OnClicked_Lambda([this]()
				{
					const FString PreflightId = ServiceProvider.Pin()->GetService<IPreflightService>()->GetNewestTaggedPreflightId();
					if (!PreflightId.IsEmpty())
					{
						const FString JobUrl = FString::Printf(TEXT("%sjob/%s"), *SubmitToolParameters.HordeParameters.HordeServerAddress, *PreflightId);
						FPlatformProcess::LaunchURL(*JobUrl, nullptr, nullptr);
					}

					return FReply::Handled();
				})
				[
					SNew(SBox)
					.VAlign(VAlign_Center)
					.HAlign(HAlign_Center)
					.MaxDesiredHeight(12)
					.MaxDesiredWidth(12)
					[
						SNew(SImage)
						.Image(FSubmitToolStyle::Get().GetBrush("AppIcon.OpenExternal"))
					]
				]
			]
		];
}

	void FPreflightValidator::ValidatePreflights(const TUniquePtr<FPreflightList>& InPreflightListPtr, const TMap<FString, FPreflightData>& InUnlinkedPreflights)
{
	if (!InPreflightListPtr.IsValid())
	{
		return;
	}

	size_t IgnoredPreflights = 0;
	size_t RunningPreflights = 0;
	TArray<const FPreflightData*, TInlineAllocator<8>> ValidPreflights;
	TArray<const FPreflightData*, TInlineAllocator<8>> FailedPreflights;
	TArray<const FPreflightData*, TInlineAllocator<8>> WarningPreflights;
	TArray<FString, TInlineAllocator<8>> UnverifiedPreflights;

	const TArray<FString>& PreflightValues = PreflightTag->GetValues();
	if(PreflightValues.Num() != 0)
	{
		for(FString PreflightId : PreflightValues)
		{
			if(PreflightId.Equals(TEXT("skip"), ESearchCase::IgnoreCase) || PreflightId.Equals(TEXT("none"), ESearchCase::IgnoreCase))
			{
				// if we have at least one skip or none value, skip the validation altogether
				Skip();
				return;
			}

			if(PreflightId.Contains(TEXT("/")))
			{
				int32 SlashIdx;
				PreflightId.FindLastChar(TCHAR('/'), SlashIdx);
				PreflightId = PreflightId.RightChop(SlashIdx + 1);
			}

			PreflightId.TrimStartAndEndInline();

			FRegexPattern Pattern = FRegexPattern(TEXT("(?:[0-9]|[a-f]){24}"), ERegexPatternFlags::CaseInsensitive);
			FRegexMatcher regex = FRegexMatcher(Pattern, PreflightId);
			bool match = regex.FindNext();
			if(match)
			{
				// Look into the linked preflights and if we don't find it check the unlinked preflights
				const FPreflightData* FoundData = InPreflightListPtr->PreflightList.FindByPredicate([&PreflightId](const FPreflightData& InData) { return InData.ID == PreflightId; }); 
				if(FoundData == nullptr)
				{
					FoundData = InUnlinkedPreflights.Find(PreflightId);
				}

				if(FoundData != nullptr && Definition != nullptr)
				{
					const FString& FingerprintReportName = GetTypedDefinition<FPreflightValidatorDefinition>()->ShelfFingerprintReportName;
					const FString* ReportedFingerprint = FingerprintReportName.IsEmpty() ? nullptr : FoundData->FindReportContent(FingerprintReportName);
					if(ReportedFingerprint != nullptr)
					{
						uint64 LocalFingerprint = 0;
						if(!FSubmitToolCoreUtils::TryHashShelfDigests(ServiceProvider.Pin()->GetService<IChangelistService>()->GetShelvedFilesInCL(), LocalFingerprint))
						{
							// A reshelve drops the digests, so fetch them once before calling the shelf unverifiable.
							if(!bRequestedDigestRefresh)
							{
								bRequestedDigestRefresh = true;
								ServiceProvider.Pin()->GetService<IChangelistService>()->RefreshShelvedDigests([this](bool bSuccess)
									{
										if(!bSuccess)
										{
											LogFailure(FString::Printf(TEXT("[%s] Could not read the shelved digests, preflights will not be checked against the current shelf."), *GetValidatorName()), true);
										}

										TSharedPtr<IPreflightService> PreflightService = ServiceProvider.Pin()->GetService<IPreflightService>();
										ValidatePreflights(PreflightService->GetPreflightData(), PreflightService->GetUnlinkedPreflights());
									});

								return;
							}

							UE_LOGF(LogValidators, Verbose, "[%ls] %ls shelf fingerprint was not compared, the local shelf has no digests", *GetValidatorName(), *PreflightId);
						}
						else if(!ReportedFingerprint->Equals(FString::Printf(TEXT("%016llX"), LocalFingerprint), ESearchCase::IgnoreCase))
						{
							LogFailure(FString::Printf(TEXT("[%s] %s ran against a different shelf than the one being submitted, reshelve and run a new preflight."), *GetValidatorName(), *PreflightId));
							FailedPreflights.Add(FoundData);
							continue;
						}
					}

					FTimespan PreflightAge = FDateTime::UtcNow() - FoundData->UpdateTime;
					switch(FoundData->CachedResults.State)
					{
						case EPreflightState::Running:
						case EPreflightState::Ready:
							++RunningPreflights;
							break;

						case EPreflightState::Completed:
							if (PreflightAge.GetTotalHours() > GetTypedDefinition<FPreflightValidatorDefinition>()->MaxPreflightAgeInHours)
							{
								LogFailure(FString::Printf(TEXT("[%s] Preflight %s is %" INT64_FMT " hours old, submitting changes with preflights older than %d hours is not recommended."), *GetValidatorName(), *PreflightId, FMath::FloorToInt(PreflightAge.GetTotalHours()), GetTypedDefinition<FPreflightValidatorDefinition>()->MaxPreflightAgeInHours));
								WarningPreflights.Add(FoundData);
							}

							switch(FoundData->CachedResults.Outcome)
							{
								case EPreflightOutcome::Success:
									FoundData->CachedResults.WasSuccessful() ? ValidPreflights.Add(FoundData) : FailedPreflights.Add(FoundData);
									break;
								case EPreflightOutcome::Unspecified:
								case EPreflightOutcome::Failure:
									FailedPreflights.Add(FoundData);
									break;
								case EPreflightOutcome::Warnings:
									if(Definition->bTreatWarningsAsErrors)
									{
										LogFailure(FString::Printf(TEXT("[%s] %s preflight has completed with warnings and they are treated as errors."), *GetValidatorName(), *PreflightId));
										FailedPreflights.Add(FoundData);
									}
									else
									{
										if (!WarningPreflights.Contains(FoundData))
										{
											WarningPreflights.Add(FoundData);
										}
										ValidPreflights.Add(FoundData);
									}
									break;
							}
							break;

						case EPreflightState::Skipped:
						case EPreflightState::Unspecified:
							FailedPreflights.Add(FoundData);
							break;

					}
				}
				else
				{
					UnverifiedPreflights.Add(PreflightId);
				}
			}
			else
			{
				UE_LOGF(LogValidators, Log, "[%ls] Tag value '%ls' is not a valid preflight id or the preflight list is empty.", *GetValidatorName(), *PreflightId);
				++IgnoredPreflights;
			}
		}
	}
	else
	{
		Skip();
		return;
	}

	if (RunningPreflights > 0)
	{
		UE_LOGF(LogValidators, Log, "[%ls] Periodically checking updated horde state... If you see your PF has finished in horde you can force a refresh in the preflight tag refresh button", *GetValidatorName());
		UE_LOGF(LogValidatorsResult, Log, "[%ls] Periodically checking updated horde state... If you see your PF has finished in horde you can force a refresh in the preflight tag refresh button", *GetValidatorName());
	}

	// Fail early even if other PF are running
	if(!FailedPreflights.IsEmpty())
	{
		for(const FPreflightData* PreflightPtr : FailedPreflights)
		{
			LogFailure(FString::Printf(TEXT("[%s] %s preflight has failed with errors."), *GetValidatorName(), *PreflightPtr->ID));

			for(const FString& ErrorString : PreflightPtr->CachedResults.Errors)
			{
				LogFailure(FString::Printf(TEXT("[%s] Reported error: %s"), *GetValidatorName(), *ErrorString));
			}
		}

		ValidationFinished(false);
	}
	else if(RunningPreflights == 0)
	{
		for (const FPreflightData* PreflightPtr : WarningPreflights)
		{
			UE_LOGF(LogValidators, Warning, "[%ls] %ls preflight has warnings.", *GetValidatorName(), *PreflightPtr->ID);
			UE_LOGF(LogValidatorsResult, Warning, "[%ls] %ls preflight has warnings.", *GetValidatorName(), *PreflightPtr->ID);
		}

		for(const FString& PreflightId : UnverifiedPreflights)
		{
			UE_LOGF(LogValidators, Error, "[%ls] %ls preflight can't be verified with Horde, check that the id is correct and there are no connection errors.", *GetValidatorName(), *PreflightId);
			UE_LOGF(LogValidatorsResult, Error, "[%ls] %ls preflight can't be verified with Horde, check that the id is correct and there are no connection errors.", *GetValidatorName(), *PreflightId);
		}		

		for(const FPreflightData* PreflightPtr : ValidPreflights)
		{
			if (!SuggestedTemplate.Template.IsEmpty() && SuggestedTemplate.Template != ServiceProvider.Pin()->GetService<IPreflightService>()->GetDefaultPreflightTemplate() && PreflightPtr->TemplateId != SuggestedTemplate.Template)
			{
				UE_LOGF(LogValidators, Warning, "[%ls] %ls preflight used template %ls, submit tool recommended preflight for your CL was %ls, make sure your changes are covered by the %ls preflight", *GetValidatorName(), *PreflightPtr->ID, *PreflightPtr->TemplateId, *SuggestedTemplate.Template, *PreflightPtr->TemplateId);
				UE_LOGF(LogValidatorsResult, Warning, "[%ls] %ls preflight used template %ls, submit tool recommended preflight for your CL was %ls, make sure your changes are covered by the %ls preflight", *GetValidatorName(), *PreflightPtr->ID, *PreflightPtr->TemplateId, *SuggestedTemplate.Template, *PreflightPtr->TemplateId);
			}

			UE_LOGF(LogValidators, Log, "[%ls] %ls preflight is valid and has succeeded", *GetValidatorName(), *PreflightPtr->ID);
			UE_LOGF(LogValidatorsResult, Log, "[%ls] %ls preflight is valid and has succeeded", *GetValidatorName(), *PreflightPtr->ID);
		}

		// A definition flagged bIsRequired has to be covered by one of the succeeding preflights. This is checked
		// against every matching definition, not just the one first-match-wins selection would have launched.
		bool bAllRequirementsCovered = true;
		TSharedPtr<IPreflightService> PreflightService = ServiceProvider.Pin()->GetService<IPreflightService>();
		for (const FPreflightTemplateDefinition* RequiredTemplate : PreflightService->GetRequiredPreflightTemplates())
		{
			const bool bIsCovered = ValidPreflights.ContainsByPredicate([RequiredTemplate](const FPreflightData* InData)
				{ return InData->TemplateId.Equals(RequiredTemplate->Template, ESearchCase::IgnoreCase); });

			if (!bIsCovered)
			{
				LogFailure(FString::Printf(TEXT("[%s] Files in this changelist require a successful preflight using template %s, none of the tagged preflights used it."), *GetValidatorName(), *RequiredTemplate->Template));
				bAllRequirementsCovered = false;
			}
		}

		for (const TPair<FString, bool>& RequiredStep : PreflightService->GetRequiredPreflightSteps())
		{
			const bool bStepRan = ValidPreflights.ContainsByPredicate([&RequiredStep](const FPreflightData* InData)
				{ return InData->ContainsStep(RequiredStep.Key, RequiredStep.Value); });

			if (!bStepRan)
			{
				LogFailure(FString::Printf(TEXT("[%s] Files in this changelist require preflight step '%s' to have %s, no tagged preflight did."), *GetValidatorName(), *RequiredStep.Key, RequiredStep.Value ? TEXT("run successfully") : TEXT("run")));
				bAllRequirementsCovered = false;
			}
		}

		ValidationFinished(bAllRequirementsCovered && ValidPreflights.Num() == (PreflightValues.Num() - IgnoredPreflights));
	}
}

void FPreflightValidator::Skip()
{
	RemoveCallbacks();
	FValidatorBase::Skip();
}

void FPreflightValidator::RemoveCallbacks()
{
	if (PreflightUpdateHandler.IsValid())
	{
		ServiceProvider.Pin()->GetService<IPreflightService>()->OnPreflightDataUpdated.Remove(PreflightUpdateHandler);
		PreflightUpdateHandler.Reset();
	}

	if (HordeConnectionFailedHandler.IsValid())
	{
		ServiceProvider.Pin()->GetService<IPreflightService>()->OnHordeConnectionFailed.Remove(HordeConnectionFailedHandler);
		HordeConnectionFailedHandler.Reset();
	}
}

void FPreflightValidator::ValidationFinished(bool bSuccess)
{
	RemoveCallbacks();
	FValidatorBase::ValidationFinished(bSuccess);
}

#undef LOCTEXT_NAMESPACE
