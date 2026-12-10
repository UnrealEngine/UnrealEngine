// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataLinkOAuthDefaultSharedData.h"

#include "HAL/PlatformMisc.h"

FDataLinkOAuthDefaultSharedData::FDataLinkOAuthDefaultSharedData()
{
	uint8 StateBytes[16];
	FPlatformMisc::GetSecureRandomBytes(StateBytes, sizeof(StateBytes));
	State = BytesToHex(StateBytes, sizeof(StateBytes));
}
