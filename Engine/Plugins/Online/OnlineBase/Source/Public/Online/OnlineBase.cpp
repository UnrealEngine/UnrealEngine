// Copyright Epic Games, Inc. All Rights Reserved.

#include "OnlineBase.h"

#include "Online/InitDependencyList.h"

static TAutoConsoleVariable<int32> CVarBuildIdOverride(
TEXT("buildidoverride"),
0,
TEXT("Sets build id used for matchmaking "));

namespace
{

FInitDependencyList& GetOnlineInitDependencyResolver()
{
	static FInitDependencyList Impl(TEXT("OnlineBase"));
	return Impl;
}

/* Anonymous */ }

TAutoConsoleVariable<int32>& GetBuildIdOverrideCVar()
{
	return CVarBuildIdOverride;
}

FOnlineInitDependencies::FOnReady FOnlineInitDependencies::OnReady;

bool FOnlineInitDependencies::IsReady()
{
	return GetOnlineInitDependencyResolver().IsReady();
}

void FOnlineInitDependencies::NotifyDependencyResolved(FName Dependency)
{
	GetOnlineInitDependencyResolver().NotifyDependencyResolved(Dependency);
}
