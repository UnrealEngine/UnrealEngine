// Copyright Epic Games, Inc. All Rights Reserved.

#include "ISMPool/ISMPoolEditorInterface.h"

static IISMPoolEditorProvider* GISMPoolEditorProvider = nullptr;

void SetISMPoolEditorProvider(IISMPoolEditorProvider* Provider)
{
	GISMPoolEditorProvider = Provider;
}

IISMPoolEditorProvider* GetISMPoolEditorProvider()
{
	return GISMPoolEditorProvider;
}
