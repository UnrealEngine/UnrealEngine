// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureManagerIngestAsyncResult.h"

#include "CaptureData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CaptureManagerIngestAsyncResult)

void UCaptureManagerIngestAsyncResult::Start(
	ECaptureManagerIngestType IngestType,
	FCaptureManagerIngestSuccess& OutSuccessDelegate,
	FCaptureManagerIngestFailed& OutFailureDelegate)
{
	ExpectedIngestType = IngestType;

	OutSuccessDelegate.BindUFunction(this, GET_FUNCTION_NAME_CHECKED(UCaptureManagerIngestAsyncResult, OnIngestSuccess));
	OutFailureDelegate.BindUFunction(this, GET_FUNCTION_NAME_CHECKED(UCaptureManagerIngestAsyncResult, OnIngestFailure));

	// The blueprint library holds the delegates (and thus only a weak intent to call back); nothing
	// else keeps this object alive across the async gap, so root ourselves until a callback fires.
	AddToRoot();
	bRooted = true;
}

void UCaptureManagerIngestAsyncResult::OnIngestSuccess(
	int32 InIngestId, ECaptureManagerIngestType InIngestType, UFootageCaptureData* FootageCaptureData)
{
	// First completion wins: ignore a callback for an unrelated ingest type, or a second callback
	// after this result already completed (bRooted is cleared by Finish on first completion).
	if (!bRooted || InIngestType != ExpectedIngestType)
	{
		return;
	}

	if (FootageCaptureData)
	{
		FCaptureManagerTakeIngestResult Result;
		Result.CaptureDataAssetPath = FSoftObjectPath(FootageCaptureData);
		SetValue(MoveTemp(Result));
	}
	else
	{
		// Defensive: the success path should always carry an asset.
		SetError(TEXT("Ingest reported success but produced no FootageCaptureData asset."));
	}
	Finish();
}

void UCaptureManagerIngestAsyncResult::OnIngestFailure(
	int32 InIngestId, ECaptureManagerIngestType InIngestType, FText ErrorMessage)
{
	// First completion wins (see OnIngestSuccess).
	if (!bRooted || InIngestType != ExpectedIngestType)
	{
		return;
	}

	SetError(ErrorMessage.ToString());
	Finish();
}

void UCaptureManagerIngestAsyncResult::Finish()
{
	if (bRooted)
	{
		bRooted = false;
		RemoveFromRoot();
	}
}
