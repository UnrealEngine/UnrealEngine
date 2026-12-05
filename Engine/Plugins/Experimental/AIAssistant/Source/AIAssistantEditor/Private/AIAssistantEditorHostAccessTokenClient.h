// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/UnrealString.h"
#include "Engine/DataAsset.h"
#include "HAL/Platform.h"

#include "AIAssistantEditorHostAccessTokenClient.generated.h"

namespace UE::AIAssistant
{
	// The data asset that holds what FEditorHostAccessToken needs to act as the assistant
	// service's Epic Account Services client. A build without it makes no host access token.
	inline const TCHAR* const HostAccessTokenClientAssetPath =
		TEXT("/AIAssistant/Data/HostAccessTokenClient.HostAccessTokenClient");
}

// The assistant service's Epic Account Services client, as far as it is kept out of source code.
// The asset is not encrypted: it only keeps the secret out of source and text files.
UCLASS()
class UAIAssistantHostAccessTokenClientData : public UDataAsset
{
	GENERATED_BODY()

public:
	// The client's secret. Never log it, and never copy it into source, config or a test.
	UPROPERTY(EditAnywhere, Category = "AIAssistant")
	FString ClientSecret;
};
