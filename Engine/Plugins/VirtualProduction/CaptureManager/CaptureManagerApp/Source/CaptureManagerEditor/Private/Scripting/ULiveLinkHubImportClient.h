// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkHubScriptStatus.h"

#include "ULiveLinkHubImportClient.generated.h"

UCLASS(BlueprintType)
class ULiveLinkHubImportClient : public UObject
{
	GENERATED_BODY()
	
public:
	ULiveLinkHubImportClient();
	~ULiveLinkHubImportClient();

	UFUNCTION(BlueprintCallable, Category = Control)
	FLiveLinkHubScriptStatus Start(int32 InTimeoutSeconds);

	UFUNCTION(BlueprintCallable, Category = Control)
	FLiveLinkHubScriptStatus Stop();

private:
	struct FImpl;
	TPimplPtr<FImpl> ImplPtr;
};
