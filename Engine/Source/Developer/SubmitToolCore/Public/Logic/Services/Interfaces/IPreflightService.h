// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logic/Services/Interfaces/ISubmitToolService.h"
#include "Models/PreflightData.h"
#include "Models/PresubmitHubPick.h"
#include "Parameters/SubmitToolParameters.h"

enum class EPreflightServiceState
{
	Idle,
	WaitingForShelf,
	StartPreflight,
	WaitingForSuggestion,
	Error,
};

/// InError is empty when Presubmit Hub answered.
using FOnPresubmitHubSuggestions = TFunction<void(const TArray<FPresubmitHubPick>& InPicks, const FString& InError)>;

class IPreflightService : public ISubmitToolService
{
public:
	// State
	virtual EPreflightServiceState GetState() const = 0;
	virtual bool IsRequestInProgress() const = 0;
	// True while a fetch is still outstanding, including the second round trip an unlinked preflight
	// needs. Distinct from IsRequestInProgress, which tracks starting a preflight rather than reading one.
	virtual bool IsFetchingPreflightInfo() const = 0;
	virtual bool GetIsHordeInformationReady() const = 0;
	// Why the last fetch from Horde failed (no connection, an HTTP error, no OAuth token); empty once Horde answers.
	virtual FString GetHordeError() const = 0;

	// Data accessors
	virtual const TUniquePtr<FPreflightList>& GetPreflightData() const = 0;
	virtual const TMap<FString, FPreflightData>& GetUnlinkedPreflights() const = 0;
	virtual TArray<const FPreflightData*> GetTaggedPreflights() const = 0;
	// Id of the latest preflight the tag names by creation time, empty when it names none.
	virtual FString GetNewestTaggedPreflightId() const = 0;

	// Config / template accessors
	virtual const FString& GetHordeServerAddress() const = 0;
	virtual const FString& GetDefaultPreflightTemplate() const = 0;
	virtual bool SelectPreflightTemplate(FPreflightTemplateDefinition& OutTemplate, bool bCheckShelveInstead = false) const = 0;
	// Every bIsRequired definition whose RegexPath matches a file in the CL. Unlike SelectPreflightTemplate this
	// does not stop at the first match, so a required definition is still reported when an earlier one also matches.
	virtual TArray<const FPreflightTemplateDefinition*> GetRequiredPreflightTemplates(bool bCheckShelveInstead = false) const = 0;
	virtual TMap<FString, bool> GetRequiredPreflightSteps(bool bCheckShelveInstead = false) const = 0;
	virtual TMap<FString, FStringFormatArg> GetFormatParameters(const FString& InTemplate = FString()) = 0;
	// Horde's page for starting a preflight of the shelf with the template SubmitTool selects, which Start opens; empty
	// when the CL has no shelved files or the preflight settings are missing.
	virtual FString GetStartPreflightUrl() = 0;

	// Presubmit Hub. Licensees have no hub, so the defaults leave the template regex route as the only one.
	virtual bool IsPresubmitHubEnabled() const { return false; }
	// Asks the hub which preflights the CL needs, best first. Answers once, possibly before returning.
	virtual void SuggestPreflights(FOnPresubmitHubSuggestions InOnSuggestions) { InOnSuggestions({}, TEXT("Presubmit Hub is not configured.")); }
	// Fetches the hub's first suggestion for the CL once, so GetStartPreflightUrl can point at it. For runs with no one to choose.
	virtual void PrefetchSuggestedPreflight() {}
	virtual bool IsSuggestionPending() const { return false; }

	// Actions
	virtual void RequestPreflight(const FString InTemplate = TEXT("")) = 0;
	virtual void FetchPreflightInfo(bool bRequeue = false, const FString& InOAuthToken = TEXT("")) = 0;

	// Delegates — non-virtual, storage lives here and is inherited by the concrete class
	FOnPreflightDataUpdated OnPreflightDataUpdated;
	FSimpleMulticastDelegate OnHordeConnectionFailed;
};

Expose_TNameOf(IPreflightService);
