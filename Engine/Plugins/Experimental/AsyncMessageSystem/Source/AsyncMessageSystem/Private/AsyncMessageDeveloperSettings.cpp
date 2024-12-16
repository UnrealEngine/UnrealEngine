// Copyright Epic Games, Inc. All Rights Reserved.

#include "AsyncMessageDeveloperSettings.h"

bool UAsyncMessageDeveloperSettings::GetShouldEnableWorldSubsystem() const
{
	return bEnableWorldSubsystem;
}

bool UAsyncMessageDeveloperSettings::GetShouldEnableWorldSubsystemInEditor() const
{
	return bEnableWorldSubsystemInEditor;
}
