// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PreflightValidator.h"

#include "CommandLine/CmdLineParameters.h"
#include "Logic/Services/Interfaces/IChangelistService.h"
#include "Logic/Services/Interfaces/IPreflightService.h"
#include "Logic/Services/Interfaces/ITagService.h"
#include "Logic/Services/Interfaces/ITelemetryService.h"
#include "Logic/TasksService.h"
#include "Logic/Validators/ValidatorFactory.h"
#include "Logging/SubmitToolLog.h"
#include "Internationalization/Regex.h"
#include "Models/ModelInterface.h"
#include "Misc/StringOutputDevice.h"
#include "Models/Tag.h"
#include "SubmitToolCoreUtils.h"

#include "HAL/PlatformProcess.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "View/SubmitToolStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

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

bool FPreflightValidator::IsHeadless() const
{
	return FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::Validate);
}

double FPreflightValidator::GetWaitForPreflightSeconds() const
{
	FString Value;
	return FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::WaitForPreflight, Value) ? FCString::Atod(*Value) : 0.0;
}

double FPreflightValidator::GetNowSeconds() const
{
	return FPlatformTime::Seconds();
}

FString FPreflightValidator::GetHordeError() const
{
	const TSharedPtr<IPreflightService> PreflightService = ServiceProvider.Pin()->GetService<IPreflightService>();
	return PreflightService.IsValid() ? PreflightService->GetHordeError() : FString();
}

bool FPreflightValidator::NeedsPreflightStarted() const
{
	if(GetLocalReadiness() != EPreflightReadiness::Ready || IsPreflightInfoPending() || !GetHordeError().IsEmpty())
	{
		return false;
	}

	if(PreflightTag == nullptr || PreflightTag->GetTagState() != ETagState::Failed || PreflightTag->GetValues().Num() != 0)
	{
		return false;
	}

	const TSharedPtr<IPreflightService> PreflightService = ServiceProvider.Pin()->GetService<IPreflightService>();
	return PreflightService.IsValid() && PreflightService->GetPreflightData().IsValid() && PreflightService->GetPreflightData()->PreflightList.Num() == 0;
}

bool FPreflightValidator::IsWaitingForPreflightStart() const
{
	if(IsHeadless() && NeedsPreflightStarted())
	{
		// The operator is pointed at the hub's first suggestion, so it is fetched before asking.
		const TSharedPtr<IPreflightService> PreflightService = ServiceProvider.Pin()->GetService<IPreflightService>();
		if(PreflightService.IsValid())
		{
			PreflightService->PrefetchSuggestedPreflight();
			if(PreflightService->IsSuggestionPending())
			{
				return true;
			}
		}
	}

	const double WaitSeconds = IsHeadless() ? GetWaitForPreflightSeconds() : 0.0;
	if(WaitSeconds <= 0.0 || !NeedsPreflightStarted())
	{
		return false;
	}

	if(!PreflightWaitDeadline.IsSet())
	{
		PreflightWaitDeadline = GetNowSeconds() + WaitSeconds;
		UE_LOGF(LogSubmitTool, Display, "[%ls] Waiting up to %.0fs for a preflight to be started for this changelist.", *GetValidatorName(), WaitSeconds);
	}

	if(GetNowSeconds() < PreflightWaitDeadline.GetValue())
	{
		return true;
	}

	// One last fetch at the deadline finds a preflight started since the previous poll.
	if(!bFetchedAtDeadline)
	{
		bFetchedAtDeadline = true;
		ServiceProvider.Pin()->GetService<IPreflightService>()->FetchPreflightInfo();
		return true;
	}
	return false;
}

EPreflightReadiness FPreflightValidator::GetLocalReadiness(TArray<FString>* OutBlocking) const
{
	const TSharedPtr<ITasksService> Tasks = ServiceProvider.Pin()->GetService<ITasksService>(TEXT("ValidationService"));
	return Tasks.IsValid() ? GetPreflightReadiness(*Tasks, OutBlocking, GetValidatorNameId()) : EPreflightReadiness::Ready;
}

bool FPreflightValidator::IsPreflightInfoPending() const
{
	// A fetch can still fill an empty tag with the newest preflight and re-validate it; a preflight starts from the shelf.
	const TSharedPtr<IPreflightService> PreflightService = ServiceProvider.Pin()->GetService<IPreflightService>();
	return (PreflightService.IsValid() && (!PreflightService->GetIsHordeInformationReady() || PreflightService->IsFetchingPreflightInfo()))
		|| (Definition->bRequireShelveOperation && !ServiceProvider.Pin()->GetService<IChangelistService>()->IsShelfReady());
}

FString FPreflightValidator::GetOperatorBlockReason() const
{
	TArray<FString> Blocking;
	const EPreflightReadiness Readiness = GetLocalReadiness(&Blocking);
	if(Readiness == EPreflightReadiness::Pending)
	{
		return FString();
	}

	if(Readiness == EPreflightReadiness::Blocked)
	{
		return FString::Printf(TEXT("Not evaluated until the local validators pass: %s."), *FString::Join(Blocking, TEXT(", ")));
	}

	if(IsPreflightInfoPending())
	{
		return FString();
	}

	const FString HordeError = GetHordeError();
	if(!HordeError.IsEmpty())
	{
		bBlockedOnHordeError = true;
		return HordeError;
	}

	if(IsWaitingForPreflightStart())
	{
		return FString();
	}

	if(PreflightTag != nullptr && PreflightTag->GetTagState() == ETagState::Failed)
	{
		return FString::Printf(TEXT("Tag %s failed validation."), *PreflightTag->Definition.GetTagId());
	}

	return FString();
}

FString FPreflightValidator::GetOperatorActionRequest() const
{
	if(!NeedsPreflightStarted() || IsWaitingForPreflightStart())
	{
		return FString();
	}

	return PreflightWaitDeadline.IsSet()
		? FString::Printf(TEXT("No preflight was started for this changelist within %.0f seconds."), GetWaitForPreflightSeconds())
		: FString(TEXT("No preflight has been started for this changelist."));
}

FString FPreflightValidator::GetOperatorActionUrl() const
{
	const TSharedPtr<IPreflightService> PreflightService = ServiceProvider.Pin()->GetService<IPreflightService>();
	return PreflightService.IsValid() ? PreflightService->GetStartPreflightUrl() : FString();
}

bool FPreflightValidator::IsWaitingOnExternalWork() const
{
	if(!GetIsRunningOrQueued())
	{
		return false;
	}

	const TSharedPtr<IPreflightService> PreflightService = ServiceProvider.Pin()->GetService<IPreflightService>();
	return IsWaitingForPreflightStart()
		|| (PreflightWaitDeadline.IsSet() && IsPreflightInfoPending() && (bFetchedAtDeadline || GetNowSeconds() < PreflightWaitDeadline.GetValue()))
		|| (PreflightService.IsValid() && PreflightService->GetTaggedPreflights().ContainsByPredicate([](const FPreflightData* InPreflight) { return InPreflight != nullptr && InPreflight->CachedResults.State != EPreflightState::Completed; }));
}

bool FPreflightValidator::CanStartTask() const
{
	// Headless evaluates a preflight only once the validators that gate one have passed; a failure among them is
	// reported through GetOperatorBlockReason.
	if(IsHeadless() && GetLocalReadiness() != EPreflightReadiness::Ready)
	{
		return false;
	}

	// Checked before deferring to the base class so the reason the row reports is the first unmet one:
	// the tag, then the preflight data, then whatever the base waits on.
	if(IsWaitingForTagValidation())
	{
		return false;
	}

	// A refresh leaves requests outstanding, and an unlinked preflight needs a second round trip, so
	// starting now would read the tag as naming a preflight that does not exist.
	const TSharedPtr<IPreflightService> PreflightService = ServiceProvider.Pin()->GetService<IPreflightService>();
	if(PreflightService.IsValid() && PreflightService->IsFetchingPreflightInfo())
	{
		return false;
	}

	return FValidatorBase::CanStartTask();
}

FString FPreflightValidator::GetQueuedStatusDetail() const
{
	if(IsHeadless() && GetLocalReadiness() == EPreflightReadiness::Pending)
	{
		return FString(TEXT("Waiting for local validators"));
	}

	if(IsWaitingForPreflightStart())
	{
		// Without a deadline the wait is for the hub's suggestion
		if(!PreflightWaitDeadline.IsSet())
		{
			return FString(TEXT("Waiting for a preflight suggestion"));
		}

		return FString::Printf(TEXT("Waiting for a preflight to be started (%.0f min left)"), (PreflightWaitDeadline.GetValue() - GetNowSeconds()) / 60.0);
	}

	if(IsWaitingForTagValidation())
	{
		return FString(TEXT("Waiting Preflight Tag"));
	}

	const TSharedPtr<IPreflightService> PreflightService = ServiceProvider.Pin()->GetService<IPreflightService>();
	if(PreflightService.IsValid() && PreflightService->IsFetchingPreflightInfo())
	{
		return FString(TEXT("Fetching preflight data"));
	}

	return FString();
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
	ReportedFingerprintMismatches.Reset();
	UnverifiedPreflightIds.Reset();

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

	if (!HordeConnectionFailedHandler.IsValid())
	{
		HordeConnectionFailedHandler = PreflightService->OnHordeConnectionFailed.AddLambda([this]()
			{
				LogFailure(FString::Printf(TEXT("[%s] %s"), *GetValidatorName(), *GetHordeError()));
				FailureReason = EFailureReason::NoResult;
				ValidationFinished(false);
			});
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
			// The row slots this in with AutoWidth and VAlign_Center, so without a floor the button is
			// only as tall as its icon less the content padding and draws as a line.
			SNew(SBox)
			.MinDesiredWidth(22)
			.MaxDesiredWidth(35)
			.MinDesiredHeight(20)
			[
				SNew(SButton)
				.ContentPadding(-5)
				.IsEnabled_Lambda([this]()
				{
					if (PreflightTag == nullptr || PreflightTag->GetTagState() != ETagState::Success || PreflightTag->GetValues().IsEmpty())
					{
						return false;
					}

					return !PreflightTag->GetValues().ContainsByPredicate([](const FString& Value)
					{
						return Value.Equals(TEXT("none"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("skip"), ESearchCase::IgnoreCase);
					});
				})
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

FString FPreflightValidator::GetJobUrl(const FString& InPFId) const
{
	return FString::Printf(TEXT("%sjob/%s"), *SubmitToolParameters.HordeParameters.HordeServerAddress, *InPFId);
}

TSharedRef<SWidget> FPreflightValidator::MakePreflightSummary(const FPreflightData& InPreflight) const
{
	FText StatusText;
	FSlateColor StatusColor;
	if (InPreflight.CachedResults.State != EPreflightState::Completed)
	{
		StatusText = LOCTEXT("PreflightRunning", "Running");
		StatusColor = FStyleColors::Warning;
	}
	else if (InPreflight.CachedResults.Outcome == EPreflightOutcome::Warnings)
	{
		StatusText = LOCTEXT("PreflightWarnings", "Completed with warnings");
		StatusColor = FStyleColors::Warning;
	}
	else if (InPreflight.CachedResults.WasSuccessful())
	{
		StatusText = LOCTEXT("PreflightSucceeded", "Succeeded");
		StatusColor = FStyleColors::Success;
	}
	else
	{
		StatusText = LOCTEXT("PreflightFailed", "Failed");
		StatusColor = FStyleColors::Error;
	}

	const FTimespan Age = FDateTime::UtcNow() - InPreflight.UpdateTime;
	const FText AgeText = Age.GetTotalHours() >= 1.0
		? FText::Format(LOCTEXT("PreflightAgeHours", "updated {0}h ago"), FMath::FloorToInt(Age.GetTotalHours()))
		: FText::Format(LOCTEXT("PreflightAgeMinutes", "updated {0}m ago"), FMath::Max(0, FMath::FloorToInt(Age.GetTotalMinutes())));

	TSharedRef<SVerticalBox> Errors = SNew(SVerticalBox);
	for (const FString& Error : InPreflight.CachedResults.Errors)
	{
		Errors->AddSlot()
		.AutoHeight()
		.Padding(12.0f, 2.0f, 0.0f, 0.0f)
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Text(FText::FromString(Error))
		];
	}

	const FString Url = GetJobUrl(InPreflight.ID);
	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Brushes.Header"))
		.Padding(10.0f, 8.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SHyperlink)
					.Text(FText::FromString(InPreflight.ID))
					.ToolTipText(FText::FromString(Url))
					.OnNavigate_Lambda([Url]() { FPlatformProcess::LaunchURL(*Url, nullptr, nullptr); })
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SNullWidget::NullWidget
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Font(FAppStyle::GetFontStyle("SmallFontBold"))
					.ColorAndOpacity(StatusColor)
					.Text(StatusText)
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 2.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(FText::Format(LOCTEXT("PreflightDetails", "{0}  -  template {1}, {2}"), FText::FromString(InPreflight.Name), FText::FromString(InPreflight.TemplateId), AgeText))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				Errors
			]
		];
}

TSharedRef<SWidget> FPreflightValidator::MakeFailureView(const TSharedRef<FFailureResolutionState>& InState) const
{
	const TSharedPtr<IPreflightService> PreflightService = ServiceProvider.Pin()->GetService<IPreflightService>();
	const TArray<const FPreflightData*> TaggedPreflights = PreflightService.IsValid() ? PreflightService->GetTaggedPreflights() : TArray<const FPreflightData*>();

	// Polls re-run ValidatePreflights without resetting the caches, so the same reason can be logged more than once.
	const FString NamePrefix = FString::Printf(TEXT("[%s] "), *GetValidatorName());
	TArray<FString> Messages = GetErrorMessages();
	Messages.Append(GetWarningMessages());
	TArray<FString> Reasons;
	for (const FString& PreflightId : UnverifiedPreflightIds)
	{
		Reasons.Add(FString::Printf(TEXT("%s could not be verified with Horde, check that the id is correct and that there are no connection errors."), *PreflightId));
	}
	for (const FString& Message : Messages)
	{
		Reasons.AddUnique(Message.StartsWith(NamePrefix) ? Message.RightChop(NamePrefix.Len()) : Message);
	}

	const bool bAnyRunning = TaggedPreflights.ContainsByPredicate([](const FPreflightData* InData) { return InData != nullptr && InData->CachedResults.State != EPreflightState::Completed; });

	const FText TagId = PreflightTag != nullptr ? FText::FromString(PreflightTag->Definition.GetTagId()) : FText::GetEmpty();
	FText Summary;
	if (PreflightTag == nullptr || PreflightTag->GetValues().IsEmpty())
	{
		Summary = FText::Format(LOCTEXT("NoPreflightTag", "This change has no {0} tag, so no preflight is linked to it."), TagId);
	}
	else if (IsWaitingForTagValidation())
	{
		Summary = FText::Format(LOCTEXT("PreflightTagNotValidated", "The {0} tag has not passed validation yet, so its preflights were not checked."), TagId);
	}
	else if (TaggedPreflights.IsEmpty())
	{
		Summary = FText::Format(LOCTEXT("NoTaggedPreflight", "None of the preflights on the {0} tag could be verified with Horde."), TagId);
	}
	else if (bAnyRunning && Reasons.IsEmpty())
	{
		Summary = LOCTEXT("PreflightStillRunning", "A tagged preflight has not finished yet, so its result is not known.");
	}
	else
	{
		Summary = LOCTEXT("PreflightRequirementsNotMet", "The preflight requirements for this change have not been met.");
	}

	TSharedRef<SVerticalBox> ReasonRows = SNew(SVerticalBox);
	for (const FString& Reason : Reasons)
	{
		ReasonRows->AddSlot()
		.AutoHeight()
		.Padding(0.0f, 1.0f)
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Text(FText::Format(LOCTEXT("ReasonBullet", "-  {0}"), FText::FromString(Reason)))
		];
	}

	TSharedRef<SVerticalBox> PreflightRows = SNew(SVerticalBox);
	for (const FPreflightData* Preflight : TaggedPreflights)
	{
		if (Preflight != nullptr)
		{
			PreflightRows->AddSlot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 6.0f)
			[
				MakePreflightSummary(*Preflight)
			];
		}
	}

	TArray<FString> RequiredTemplates;
	if (PreflightService.IsValid())
	{
		for (const FPreflightTemplateDefinition* Required : PreflightService->GetRequiredPreflightTemplates())
		{
			RequiredTemplates.AddUnique(Required->Template);
		}
	}

	const bool bShowSuggested = PreflightService.IsValid() && !SuggestedTemplate.Template.IsEmpty() && SuggestedTemplate.Template != PreflightService->GetDefaultPreflightTemplate();
	const FString NewestId = PreflightService.IsValid() ? PreflightService->GetNewestTaggedPreflightId() : FString();

	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 6.0f)
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Text(Summary)
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 12.0f)
		[
			SNew(SBox)
			.Visibility(Reasons.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
			[
				ReasonRows
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 4.0f)
		[
			SNew(STextBlock)
			.Visibility(TaggedPreflights.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
			.Font(FAppStyle::GetFontStyle("NormalFontBold"))
			.Text(FText::Format(LOCTEXT("TaggedPreflightsHeading", "Tagged {0}|plural(one=preflight,other=preflights)"), TaggedPreflights.Num()))
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 6.0f)
		[
			PreflightRows
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Visibility(RequiredTemplates.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
			.AutoWrapText(true)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Text(FText::Format(LOCTEXT("RequiredTemplates", "Required templates for these files: {0}"), FText::FromString(FString::Join(RequiredTemplates, TEXT(", ")))))
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Visibility(bShowSuggested ? EVisibility::Visible : EVisibility::Collapsed)
			.AutoWrapText(true)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Text(FText::Format(LOCTEXT("SuggestedTemplate", "Suggested template for this change: {0}"), FText::FromString(SuggestedTemplate.Template)))
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 8.0f, 0.0f, 12.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Visibility(NewestId.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
				.Text(LOCTEXT("OpenNewestPreflight", "Open latest preflight"))
				.OnClicked_Lambda([Url = GetJobUrl(NewestId)]()
				{
					FPlatformProcess::LaunchURL(*Url, nullptr, nullptr);
					return FReply::Handled();
				})
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 6.0f)
		[
			SNew(STextBlock)
			.Font(FAppStyle::GetFontStyle("NormalFontBold"))
			.Text(LOCTEXT("PreflightHowToContinue", "How do you want to continue?"))
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			MakeFailureResolutionOptionsWidget(InState)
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
					const FString& FingerprintMetadataKey = GetTypedDefinition<FPreflightValidatorDefinition>()->ShelfFingerprintMetadataKey;
					FString FingerprintPayload;
					uint64 PreflightedFingerprint = 0;
					int32 PreflightedFileCount = 0;

					const bool bHasFingerprint = !FingerprintMetadataKey.IsEmpty() && FoundData->TryGetMetadataValue(FingerprintMetadataKey, FingerprintPayload);

					// Horde published something this build cannot read, which is a version skew rather than a
					// shelf that does not match. Stealth mode does not cover it, it needs fixing either way.
					if(bHasFingerprint && !FSubmitToolCoreUtils::TryParseShelfFingerprint(FingerprintPayload, PreflightedFingerprint, PreflightedFileCount))
					{
						LogFailure(FString::Printf(TEXT("[%s] %s published a shelf fingerprint this version of SubmitTool cannot read (\"%s\"), the shelf was not verified against it. Update SubmitTool."), *GetValidatorName(), *PreflightId, *FingerprintPayload), true);
					}
					else if(bHasFingerprint)
					{
						uint64 LocalFingerprint = 0;
						int32 LocalFileCount = 0;
						if(!FSubmitToolCoreUtils::TryHashShelfDigests(ServiceProvider.Pin()->GetService<IChangelistService>()->GetShelvedFilesInCL(), LocalFingerprint, LocalFileCount))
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
						else if(PreflightedFingerprint != LocalFingerprint)
						{
							bool bAlreadyReported = false;
							ReportedFingerprintMismatches.Add(PreflightId, &bAlreadyReported);

							if(!bAlreadyReported)
							{
								if(TSharedPtr<ITelemetryService> TelemetryService = ServiceProvider.Pin()->GetService<ITelemetryService>())
								{
									TelemetryService->CustomEvent(TEXT("SubmitTool.PreflightShelfFingerprintMismatch"), MakeAnalyticsEventAttributeArray(
										TEXT("PreflightId"), PreflightId,
										TEXT("PreflightedFileCount"), PreflightedFileCount,
										TEXT("LocalFileCount"), LocalFileCount
									));
								}
							}

							// Equal counts mean a shelved file was edited, so the counts would only add noise.
							const FString MismatchDetail = PreflightedFileCount == LocalFileCount
								? FString(TEXT("the content of the shelved files changed"))
								: FString::Printf(TEXT("preflighted %d files, the shelf now has %d"), PreflightedFileCount, LocalFileCount);

							if(GetTypedDefinition<FPreflightValidatorDefinition>()->bShelfFingerprintStealthMode)
							{
								UE_LOGF(LogValidators, Verbose, "[%ls] %ls ran against a different shelf than the one being submitted (%ls), reporting only", *GetValidatorName(), *PreflightId, *MismatchDetail);
							}
							else
							{
								LogFailure(FString::Printf(TEXT("[%s] %s ran against a different shelf than the one being submitted (%s), reshelve and run a new preflight."), *GetValidatorName(), *PreflightId, *MismatchDetail));
								FailedPreflights.Add(FoundData);
								continue;
							}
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
									if(Definition->bTreatWarningsAsErrors && !GetTypedDefinition<FPreflightValidatorDefinition>()->WarningsAllowedTemplates.Contains(FoundData->TemplateId))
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

	UnverifiedPreflightIds = TArray<FString>(UnverifiedPreflights);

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
			// With the hub the user picks among its suggestions, so differing from the static match is expected
			if (!ServiceProvider.Pin()->GetService<IPreflightService>()->IsPresubmitHubEnabled() && !SuggestedTemplate.Template.IsEmpty() && SuggestedTemplate.Template != ServiceProvider.Pin()->GetService<IPreflightService>()->GetDefaultPreflightTemplate() && PreflightPtr->TemplateId != SuggestedTemplate.Template)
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
	// FailBlockedTask reports Errors; a Horde error produced no result.
	if(!bSuccess && bBlockedOnHordeError)
	{
		FailureReason = EFailureReason::NoResult;
	}
	bBlockedOnHordeError = false;
	RemoveCallbacks();
	FValidatorBase::ValidationFinished(bSuccess);
}

#undef LOCTEXT_NAMESPACE
