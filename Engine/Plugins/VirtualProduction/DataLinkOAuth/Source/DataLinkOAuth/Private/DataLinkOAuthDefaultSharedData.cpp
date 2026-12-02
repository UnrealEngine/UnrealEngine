// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataLinkOAuthDefaultSharedData.h"

#include "HAL/PlatformMisc.h"

FDataLinkOAuthDefaultSharedData::FDataLinkOAuthDefaultSharedData()
{
	uint8 StateBytes[16];
	FPlatformMisc::GetSecureRandomBytes(StateBytes, sizeof(StateBytes));
	State = BytesToHex(StateBytes, sizeof(StateBytes));
}
