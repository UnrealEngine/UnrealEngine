// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkHubScriptStatus.h"

bool FLiveLinkHubScriptStatus::IsValid() const
{
	// Since we can't force the status object to be constructed with a valid state (UObjects require default 
	// constructor) we use this function to verify it.
	return (bSuccess && ErrorMessage.IsEmpty()) || (!bSuccess && !ErrorMessage.IsEmpty());
}

FLiveLinkHubScriptStatus FLiveLinkHubScriptStatus::Error(FText InErrorMessage)
{
	FLiveLinkHubScriptStatus Status;
	Status.bSuccess = false;
	Status.ErrorMessage = MoveTemp(InErrorMessage);

	check(Status.IsValid());
	return Status;
}

FLiveLinkHubScriptStatus FLiveLinkHubScriptStatus::Success()
{
	FLiveLinkHubScriptStatus Status;
	Status.bSuccess = true;

	check(Status.IsValid());
	return Status;
}
