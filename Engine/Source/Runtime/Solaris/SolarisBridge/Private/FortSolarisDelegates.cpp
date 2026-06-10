// Copyright Epic Games, Inc. All Rights Reserved.

#include "FortSolarisDelegates.h"

bool FFortSolarisDelegates::AreBuiltinPluginsLoading()
{
	if (AreBuiltinPluginsLoadingHelper.IsBound())
	{
		return AreBuiltinPluginsLoadingHelper.Execute();
	}
	return false;
}

FFortSolarisDelegates::FOnKnownLoadBuiltinPluginsCompleted FFortSolarisDelegates::OnKnownLoadBuiltinPluginsCompleted;
FFortSolarisDelegates::FAreBuiltinPluginsLoading FFortSolarisDelegates::AreBuiltinPluginsLoadingHelper;
