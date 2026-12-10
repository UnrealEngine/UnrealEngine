// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logic/Validators/ValidatorBase.h"
#include "Models/PreflightData.h"

class IPreflightService;
enum class EPreflightReadiness : uint8;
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
	virtual FString GetOperatorActionRequest() const override;
	virtual FString GetOperatorActionUrl() const override;
	virtual bool IsWaitingOnExternalWork() const override;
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

	/// Headless only: whether the validators that gate a preflight allow this one to be evaluated.
	EPreflightReadiness GetLocalReadiness(TArray<FString>* OutBlocking = nullptr) const;

	/// True while Horde has not answered or a fetch is in flight, which can still fill an empty tag.
	bool IsPreflightInfoPending() const;

	/// Why the last fetch from Horde failed, empty once Horde answers.
	FString GetHordeError() const;

	virtual bool IsHeadless() const;

	/// True when headless would ask the operator to start a preflight: the gating validators passed, Horde's last
	/// answer succeeded, the tag is empty and Horde links no preflight to the CL.
	bool NeedsPreflightStarted() const;

	/// True while -wait-for-preflight holds off asking: NeedsPreflightStarted, and the wait that began the first time it
	/// held has not run out.
	bool IsWaitingForPreflightStart() const;

	/// Seconds of -wait-for-preflight, or 0 when it is not given.
	virtual double GetWaitForPreflightSeconds() const;
	virtual double GetNowSeconds() const;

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

	/// When -wait-for-preflight stops waiting; set the first time NeedsPreflightStarted holds.
	mutable TOptional<double> PreflightWaitDeadline;
	mutable bool bFetchedAtDeadline = false;
	/// Set when GetOperatorBlockReason reports a Horde error, so the failure it leads to is reported as no result.
	mutable bool bBlockedOnHordeError = false;
};
