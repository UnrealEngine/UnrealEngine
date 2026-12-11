// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Logic/Services/Interfaces/IChangelistService.h"
#include "Logic/Services/Interfaces/IPreflightService.h"
#include "Logic/ProcessWrapper.h"
#include "Logic/Services/Interfaces/IDialogService.h"

class FSubmitToolServiceProvider;
class FModelInterface;
class IHttpRequest;

class FPreflightService final : public IPreflightService
{
public:
	FPreflightService() = delete;
	FPreflightService(
		const FHordeParameters& InSettings,
		FModelInterface* InModelInterface,
		TWeakPtr<FSubmitToolServiceProvider> InServiceProvider);
	~FPreflightService();

	virtual bool IsPresubmitHubEnabled() const override;
	virtual void SuggestPreflights(FOnPresubmitHubSuggestions InOnSuggestions) override;
	virtual void PrefetchSuggestedPreflight() override;
	virtual bool IsSuggestionPending() const override { return bSuggestionPending; }

	virtual void RequestPreflight(const FString InTemplate = TEXT("")) override;
	virtual void FetchPreflightInfo(bool bRequeue = false, const FString& InOAuthToken = TEXT("")) override;

	virtual EPreflightServiceState GetState() const override { return State; }
	virtual bool IsRequestInProgress() const override { return State != EPreflightServiceState::Idle; }
	virtual bool IsFetchingPreflightInfo() const override;
	virtual const TUniquePtr<FPreflightList>& GetPreflightData() const override { return HordePreflights; }
	virtual const TMap<FString, FPreflightData>& GetUnlinkedPreflights() const override { return UnlinkedHordePreflights; }
	virtual const FString& GetHordeServerAddress() const override { return Definition.HordeServerAddress; }
	virtual const FString& GetDefaultPreflightTemplate() const override { return Definition.DefaultPreflightTemplate; }
	virtual bool GetIsHordeInformationReady() const override { return bHordeInformationReady; }
	virtual FString GetHordeError() const override { return HordeError; }

	virtual TArray<const FPreflightData*> GetTaggedPreflights() const override;
	virtual FString GetNewestTaggedPreflightId() const override;
	virtual TMap<FString, FStringFormatArg> GetFormatParameters(const FString& InTemplate = FString()) override;
	virtual FString GetStartPreflightUrl() override;
	virtual bool SelectPreflightTemplate(FPreflightTemplateDefinition& OutTemplate, bool bCheckShelveInstead = false) const override;
	virtual TArray<const FPreflightTemplateDefinition*> GetRequiredPreflightTemplates(bool bCheckShelveInstead = false) const override;
	virtual TMap<FString, bool> GetRequiredPreflightSteps(bool bCheckShelveInstead = false) const override;

private:
	void QueueFetch(bool bRequeue, float InSeconds);

	void Requeue();

	void StartPreflight(const FString& InTemplate);
	// Opens Horde's start page for InTemplateId, or for the template the ini selects when it is empty.
	// InQueryParams replaces the ini's extra query string when it is not empty. InLaunchUrl, when not empty, is opened instead.
	void StartConfiguredPreflight(const FString& InTemplateId, const FString& InQueryParams = FString(), const FString& InLaunchUrl = FString());
	// Asks the hub, then lets the user pick among its suggestions. Falls back to StartConfiguredPreflight.
	void StartHubPreflight();
	// The absolute Horde link for a pick: the hub's own launchUrl made absolute.
	FString MakeHubLaunchUrl(const FPresubmitHubPick& InPick) const;
	// The index of the pick to start, FPresubmitHubPicker::OtherTemplate for Horde's own page, or INDEX_NONE when the user declines.
	int32 ChoosePick(const TArray<FPresubmitHubPick>& InPicks) const;
	// Runs InWork with a Horde token, or with an empty one when none can be had.
	void WithHordeToken(TFunction<void(const FString&)> InWork);
	// The CL the hub is asked about, empty when there is none to ask for.
	FString GetHubCommitId() const;
	// The start page's format arguments for InTemplateId, or for the selected template when it is empty.
	TMap<FString, FStringFormatArg> GetStartPreflightFormat(const FString& InTemplateId);
	FString GetAdditionalTasksString(const FPreflightTemplateDefinition& InTemplate, bool bCheckShelveInstead = false) const;
	FString GetQueryParamsString(const FPreflightTemplateDefinition& InTemplate, bool bCheckShelveInstead = false) const;
	void RefreshStreamName();

	// The file set every RegexPath in the ini is matched against.
	const TArray<FSCFileRef>& GetFilesToMatch(bool bCheckShelveInstead) const;

	void FetchUnlinkedPreflight(const FString& InPreflightId, bool bRequeue, const FString& InOAuthToken);

	EDialogFactoryResult ShowUpdatePreflightTagDialog() const;
	bool Tick(float DeltaTime);

	// Definitions from the ini
	const FHordeParameters Definition;

	// services we depend on
	TWeakPtr<FSubmitToolServiceProvider> ServiceProvider;
	FTag* PreflightTag;
	FModelInterface* ModelInterface;

	// local data
	bool bStopAskingTagUpdate = false;
	bool bHordeInformationReady = false;
	bool bSuggestionPending = false;
	// The hub's first pick for SuggestedForCommit, when it gave one.
	TOptional<FPresubmitHubPick> TopHubPick;
	FString SuggestedForCommit;
	FDateTime LastRequest = FDateTime::MinValue();
	EPreflightServiceState State;
	FTSTicker::FDelegateHandle TickHandle;
	FString LastErrorMessage;
	FString HordeError;
	TUniquePtr<FPreflightList> HordePreflights;
	TMap<FString, FPreflightData> UnlinkedHordePreflights;

	FString StreamName;
	FString TemplateId;

	// Fetch Preflight
	TSharedPtr<IHttpRequest> LinkedPFRequest = nullptr;
	TMap<FString, TSharedPtr<IHttpRequest>> UnlinkedPFRequests;
	int8 ActiveUnlinkedRequests = 0;
};

Expose_TNameOf(FPreflightService);