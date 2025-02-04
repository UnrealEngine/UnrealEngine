// Copyright Epic Games, Inc. All Rights Reserved.

#include "ULiveLinkHubNetworkCaptureDevice.h"

TMap<FString, FPropertyValue> ULiveLinkHubNetworkCaptureDevice::GetCreationParameters()
{
	check(!IPAddress.IsEmpty());
	check(Port != 0);

	TMap<FString, FPropertyValue> ParamValues;
	ParamValues.Emplace(TEXT("IpAddress"), MakePropertyValue<FString>(IPAddress));
	ParamValues.Emplace(TEXT("Port"), MakePropertyValue<int64>(Port));
	return ParamValues;
}

