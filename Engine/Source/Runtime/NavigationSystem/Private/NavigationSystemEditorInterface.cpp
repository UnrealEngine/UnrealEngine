// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationSystemEditorInterface.h"

static INavigationSystemEditorProvider* GNavigationSystemEditorProvider = nullptr;

void SetNavigationSystemEditorProvider(INavigationSystemEditorProvider* Provider)
{
	GNavigationSystemEditorProvider = Provider;
}

INavigationSystemEditorProvider* GetNavigationSystemEditorProvider()
{
	return GNavigationSystemEditorProvider;
}

FNavSysOnEditorMapOpened& NavSysOnEditorMapOpened()
{
	static FNavSysOnEditorMapOpened Delegate;
	return Delegate;
}
