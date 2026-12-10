// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logic/Services/Interfaces/ISubmitToolService.h"
#include "Logic/Services/Interfaces/ISTSourceControlService.h"
#include "Logic/Validators/ValidatorDefinition.h"
#include "Models/SCFile.h"

DECLARE_MULTICAST_DELEGATE(FOnCLDescriptionUpdated)
DECLARE_DELEGATE_OneParam(FOnChangeListReadyDelegate, bool /*bValidState*/)
DECLARE_DELEGATE_OneParam(FOnChangelistRefreshDelegate, ETaskArea /*ChangedValue*/)

// State of any provider-side step that prepares a P4 shelf separately from the
// working tree (e.g. bridges from a non-P4 VCS). P4-native providers return
// NotApplicable; the UI uses that to hide the related indicator entirely.
enum class EShelfProvisionState : uint8
{
	NotApplicable,
	Idle,
	Provisioning,
	Refreshing,
	Ready,
};

class IChangelistService : public ISubmitToolService
{
public:
	// The P4 changelist number for this change, or "" if none currently exists
	virtual const FString GetCLID() const = 0;

	// The revision identifier the user sees in the UI for this change.
	virtual const FString GetUserFacingId() const = 0;
	virtual FText GetUserFacingIdLabel() const = 0;
	
	virtual int64 GetUpstreamBaseChangelist() const
	{
		return FCString::Atoi64(*GetCLID()); 
	}

	// Request that the provider make a P4 shelf available for downstream services.
	virtual void RequestShelfProvision()
	{
	}
	
	virtual EShelfProvisionState GetShelfProvisionState() const
	{
		return EShelfProvisionState::NotApplicable;
	}
	virtual FText GetShelfProvisionDetail() const
	{
		return FText::GetEmpty();
	}
	
	virtual FString BuildIncrementalCacheKey() const = 0;

	virtual const FString& GetCLDescription() = 0;
	virtual bool SetCLDescription(const FString& NewDescription, bool bNotifyEvent = false) = 0;
	virtual const TArray<FSCFileRef>& GetFilesInCL() const = 0;
	virtual const TArray<FSCFileRef>& GetShelvedFilesInCL() const = 0;
	virtual bool HasShelvedFiles() const = 0;
	virtual bool HasP4OperationsRunning() const = 0;
	virtual bool IsChangelistReady() const = 0;
	virtual bool IsShelfReady() const = 0;
	virtual bool IsShelfComplete() const = 0;
	virtual const TMap<FString, FString>& GetOpenFilesInChangelists() const = 0;

	virtual void Init() = 0;
	virtual void Submit(const FString& InDescriptionAddendum = TEXT(""), TFunction<void(const FSCCommand&)> OnComplete = nullptr) = 0;
	virtual void CreateCLFromDefaultCL() = 0;
	virtual void FetchChangelistDataAsync() = 0;
	virtual void RevertUnchangedFiles(TFunction<void(const FSCCommand&)> OnComplete = nullptr) = 0;
	virtual void UpdateP4CLDescription() = 0;
	virtual void UpdateP4CLDescriptionSynchronously() = 0;
	virtual void DeleteShelvedFiles(TFunction<void(const FSCCommand&)> OnComplete = nullptr) = 0;
	virtual void ReplaceShelvedFiles(TFunction<void(const FSCCommand&)> OnComplete = nullptr) = 0;
	virtual void CreateShelvedFiles(TFunction<void(const FSCCommand&)> OnComplete = nullptr) = 0;
	virtual void UpdateShelvedFiles(TArray<FString> InFiles, TFunction<void(const FSCCommand&)> OnComplete = nullptr) = 0;
	virtual void CheckShelfIsUpToDate(TFunction<void(bool, TArray<FString>)> OnComplete) = 0;
	virtual void EnsureShelfIsCurrent(TFunction<void(bool)> OnShelfReady = nullptr) = 0;
	virtual void RefreshShelvedDigests(TFunction<void(bool)> OnComplete) = 0;
	virtual void CancelP4Operations() = 0;

	FOnCLDescriptionUpdated OnCLDescriptionUpdated;
};

Expose_TNameOf(IChangelistService);
