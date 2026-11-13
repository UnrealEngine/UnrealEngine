// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logic/Validators/ValidatorBase.h"
#include "Models/PreflightData.h"

class IPreflightService;
class SWidget;

namespace SubmitToolParseConstants
{
	const FString PreflightValidator = TEXT("PreflightValidator");
}

class FPreflightValidator : public FValidatorBase
{
public:
	FPreflightValidator(const FName& InNameId, const FSubmitToolParameters& InParameters, TSharedRef<FSubmitToolServiceProvider> InServiceProvider, const FString& InDefinition);

	virtual void ParseDefinition(const FString& InDefinition) override;
	virtual bool Activate() override;

	virtual bool Validate(const FString& InCLDescription, const TArray<FSCFileRef>& InFilteredFilesInCL, const TArray<const FTag*>& InTags) override;
	virtual const FString& GetValidatorTypeName() const override { return SubmitToolParseConstants::PreflightValidator; }

	virtual const FString GetPopupMessageWhenFailedText() const override;
	virtual bool CanStartTask() const override;
	virtual FString GetQueuedStatusDetail() const override;
	virtual FString GetOperatorBlockReason() const override;
	virtual TSharedPtr<SWidget> GetValidatorUI() const override;
	virtual TSharedRef<SWidget> MakeFailureView(const TSharedRef<FFailureResolutionState>& InState) const override;
protected:
	const FString GetURLTextblock(const FString& InPFId) const;
	FString GetJobUrl(const FString& InPFId) const;
	TSharedRef<SWidget> MakePreflightSummary(const FPreflightData& InPreflight) const;

	///
	/// True while the tag holds a value the Tag validator has not looked at yet, so its values cannot be trusted
	///
	bool IsWaitingForTagValidation() const;

	void ValidatePreflights(const TUniquePtr<FPreflightList>& InPreflightList, const TMap<FString, FPreflightData>& InUnlinkedPreflights);
	virtual void Skip() override;

	void RemoveCallbacks();

	FTag* PreflightTag = nullptr;

	FPreflightTemplateDefinition SuggestedTemplate;

	bool bRequestedDigestRefresh = false;

	// Stealth mode leaves validation running, so polls re-report the same preflight.
	TSet<FString> ReportedFingerprintMismatches;

	// Tag values that look like preflight ids but are not in the Horde data.
	TArray<FString> UnverifiedPreflightIds;

	virtual void ValidationFinished(bool bSuccess) override;
	FDelegateHandle PreflightUpdateHandler;
	FDelegateHandle HordeConnectionFailedHandler;
};
