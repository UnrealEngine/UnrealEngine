// Copyright Epic Games, Inc. All Rights Reserved.

#include "StatusBarService.h"

namespace
{
	IStatusBarService* GStatusBarService = nullptr;
}

void SetStatusBarService(IStatusBarService* InService)
{
	GStatusBarService = InService;
}

IStatusBarService* GetStatusBarService()
{
	return GStatusBarService;
}
