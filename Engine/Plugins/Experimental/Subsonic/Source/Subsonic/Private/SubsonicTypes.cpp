// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicTypes.h"

uint32 GetTypeHash(FSubsonicEventInstance Instance)
{
	return GetTypeHash(Instance.RawHandle);
}
