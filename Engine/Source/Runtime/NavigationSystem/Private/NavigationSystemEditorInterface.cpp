// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
