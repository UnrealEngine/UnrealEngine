// Copyright Epic Games, Inc. All Rights Reserved.

#include "ULiveLinkHubArchiveCaptureDevice.h"

TMap<FString, FPropertyValue> ULiveLinkHubArchiveCaptureDevice::GetCreationParameters()
{
	check(!ArchivePath.IsEmpty());

	TMap<FString, FPropertyValue> ParamValues;
	ParamValues.Emplace(TEXT("StoragePath"), MakePropertyValue<FString>(ArchivePath));
	return ParamValues;
}
