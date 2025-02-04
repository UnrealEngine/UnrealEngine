// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkHubScriptStatus.generated.h"

USTRUCT(BlueprintType)
struct FLiveLinkHubScriptStatus
{
	GENERATED_BODY()

	static FLiveLinkHubScriptStatus Success();
	static FLiveLinkHubScriptStatus Error(FText InErrorMessage);

	bool IsValid() const;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Status)
	bool bSuccess = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Status)
	FText ErrorMessage;
};
